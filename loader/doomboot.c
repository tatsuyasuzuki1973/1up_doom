/* doomboot: runs prboom_libretro.so on an Arcade1Up Partycade 8223, with no
 * menu system around it.
 *
 *   doomboot CORE WADDIR SAVEDIR
 *
 * With one WAD in WADDIR it starts straight away, with more it asks first.
 * Exit status: 0 = the game was left, 9 = left from the picker, else failure.
 *
 * Cabinet: 1024x768 panel mounted on its side, buttons on the "uart-keys"
 * input device, SDL 2.0.7 with the KMSDRM driver.
 *
 * Environment, for testing on a PC:
 *   DOOM_INPUT   input device (default: the one called uart-keys)
 *   DOOM_SHOT    prefix; saves the screen as BMP every DOOM_EVERY frames
 *
 * How the picture gets to the screen; each can be turned off to compare:
 *   DOOM_VSYNC=0   set the mode for every frame, as SDL 2.0.7 does by default,
 *                  instead of queueing page flips
 *   DOOM_565=0     let SDL turn the 16-bit picture into 32 bits
 *   DOOM_TEX=1     one texture instead of three in turn (2 also works)
 *   DOOM_THREAD=0  draw on the game's thread; the game then waits for the panel
 *   DOOM_RES=320   320x200 as in the original, instead of 384x288, whose pixels
 *                  the panel shows at exactly twice their size
 *   DOOM_MAPHALF=0 draw the map every frame instead of every other one
 *   DOOM_PROF=1    on leaving, print where the time of a frame went, how many
 *                  frames the display really switched to, and what failed
 *
 * A menu system that starts doomboot can add its own status line below the
 * picture: build with -DSTATUS_LINE='"file"', where the file has
 *   bool status_on(void)               false: behave as if standalone
 *   void status_line(double fps)       draws; fps is the full speed
 * With it on, the volume keys are left to the menu system.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _LARGEFILE64_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <drm/drm.h>
#include <SDL2/SDL.h>
#include "libretro.h"

#define VOLUME_FILE "/data/spk_volume"
#define VOLUME_SYS  "/sys/devices/platform/uart-keys/scaled"
#define MAX_WADS 12

static const char *options[][2] = {
   { "prboom-two_buttons", "enabled" },
   { "prboom-turn_speed",  "150" },
   { "prboom-resolution",  "384x288" },     /* DOOM_RES=320 */
   { "prboom-map_panel",   "enabled" },
   { "prboom-map_half_rate", "enabled" },   /* DOOM_MAPHALF=0 */
   { "prboom-profile",     "disabled" },    /* DOOM_PROF=1 */
   { "prboom-mmap_wads",   "enabled" },   /* 128 MB of RAM: page the WAD in */
   { NULL, NULL }
};

static SDL_Renderer *ren;
static SDL_Window   *win;
static SDL_Texture  *tex[3];
static unsigned tex_w, tex_h, tex_count = 3, tex_at;
static bool direct565 = true, threaded, profiling;
static int picture_level = 255;   /* brightness; a status line may lower it */
static float aspect;
static SDL_AudioDeviceID speaker;
static bool playing, quit_game;
static unsigned rate, queue_low, queue_high;
static SDL_atomic_t shown;
static const char *save_dir;
static int input_fd = -1;

/* ---- buttons ---- */
enum { K_UP, K_DOWN, K_LEFT, K_RIGHT, K_1, K_2, K_COIN, K_START, K_COUNT };
static const unsigned short codes[K_COUNT] =
   { KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, 0x130, 0x131, 0x136, 0x137 };
static const unsigned char pad[K_COUNT] = {
   RETRO_DEVICE_ID_JOYPAD_UP, RETRO_DEVICE_ID_JOYPAD_DOWN, RETRO_DEVICE_ID_JOYPAD_LEFT, RETRO_DEVICE_ID_JOYPAD_RIGHT,
   RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A, RETRO_DEVICE_ID_JOYPAD_SELECT, RETRO_DEVICE_ID_JOYPAD_START };
static bool held[K_COUNT], pressed[K_COUNT];
static Uint32 both_since, start_since;

static const int volume_table[16] = { 0, 2, 4, 6, 8, 10, 12, 14, 16, 17, 18, 19, 20, 21, 22, 23 };
static int volume = 4;
static Uint32 volume_shown;

static void write_number(const char *path, int n)
{
   char b[16];
   int fd = open(path, O_WRONLY | O_TRUNC);
   if (fd < 0)
      return;
   if (write(fd, b, snprintf(b, sizeof b, "%d\n", n)) < 0)
      fprintf(stderr, "cannot write %s\n", path);
   close(fd);
}

static void read_volume(void)
{
   char b[16] = "";
   int fd = open(VOLUME_FILE, O_RDONLY);
   if (fd < 0)
      return;
   if (read(fd, b, sizeof b - 1) > 0)
      volume = atoi(b);
   close(fd);
   volume = volume < 0 ? 0 : volume > 15 ? 15 : volume;
}

/* The same steps the stock software takes, so its volume stays in step */
static bool status_on(void);
static void change_volume(int by)
{
   char cmd[160];
   if (status_on() || access(VOLUME_FILE, W_OK))
      return;
   volume += by;
   volume = volume < 0 ? 0 : volume > 15 ? 15 : volume;
   write_number(VOLUME_FILE, volume);
   write_number(VOLUME_SYS, volume);
   snprintf(cmd, sizeof cmd, "amixer -q cset name='Headphone Switch' %s; amixer -q cset name='Headphone Volume' %d",
         volume ? "on" : "off", volume_table[volume]);
   if (system(cmd))
      fprintf(stderr, "amixer failed\n");
   volume_shown = SDL_GetTicks() | 1;
}

static void open_input(void)
{
   char path[64], name[64];
   int i;
   if (getenv("DOOM_INPUT"))
   {
      input_fd = open(getenv("DOOM_INPUT"), O_RDONLY | O_NONBLOCK);
      return;
   }
   for (i = 0; i < 16; i++)
   {
      ssize_t n;
      int fd;
      snprintf(path, sizeof path, "/sys/class/input/event%d/device/name", i);
      if ((fd = open(path, O_RDONLY)) < 0)
         continue;
      n = read(fd, name, sizeof name - 1);
      close(fd);
      name[n > 0 ? n : 0] = 0;
      if (strncmp(name, "uart-keys", 9))
         continue;
      snprintf(path, sizeof path, "/dev/input/event%d", i);
      input_fd = open(path, O_RDONLY | O_NONBLOCK);
      return;
   }
}

/* Reads the buttons; true when the player asks to leave */
static bool read_input(void)
{
   struct input_event e;
   SDL_Event ev;
   Uint32 now;
   int i;

   memset(pressed, 0, sizeof pressed);
   while (SDL_PollEvent(&ev))
      if (ev.type == SDL_QUIT)
         return true;
   while (input_fd >= 0 && read(input_fd, &e, sizeof e) == (ssize_t)sizeof e)
   {
      if (e.type != EV_KEY || e.value > 1)
         continue;
      if (e.value && e.code == KEY_VOLUMEUP)
         change_volume(1);
      if (e.value && e.code == KEY_VOLUMEDOWN)
         change_volume(-1);
      for (i = 0; i < K_COUNT; i++)
         if (e.code == codes[i])
         {
            held[i] = e.value != 0;
            if (e.value)
               pressed[i] = true;
         }
   }
   now = SDL_GetTicks() | 1;
   both_since  = held[K_COIN] && held[K_START] ? (both_since ? both_since : now) : 0;
   start_since = held[K_START] ? (start_since ? start_since : now) : 0;
   return (both_since && now - both_since > 1500) || (start_since && now - start_since > 3000);
}

/* ---- drawing: x and y as the player sees them, 768 wide and 1024 high ---- */
static void rect(int x, int y, int w, int h)
{
   SDL_Rect r = { y, 768 - x - w, h, w };
   SDL_RenderFillRect(ren, &r);
}

/* 3x5 letters, one octal digit a row */
static void text(const char *s, int x, int y, int size)
{
   static const unsigned short az[26] = {
      025755, 065656, 034443, 065556, 074647, 074644, 034553, 055755, 072227, 011152, 055655, 044447, 057755,
      065555, 025552, 065644, 025563, 065655, 034216, 072222, 055557, 055552, 055775, 055255, 055222, 071247 };
   static const unsigned short digit[10] = {
      075557, 026227, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717 };
   int row, col;
   for (; *s; s++, x += size * 4)
   {
      int c = *s >= 'a' && *s <= 'z' ? *s - 32 : *s;
      unsigned g = c >= 'A' && c <= 'Z' ? az[c - 'A'] : c >= '0' && c <= '9' ? digit[c - '0'] : 0;
      for (row = 0; row < 5; row++)
         for (col = 0; col < 3; col++)
            if (g >> ((4 - row) * 3 + 2 - col) & 1)
               rect(x + col * size, y + row * size, size, size);
   }
}

#ifdef STATUS_LINE
#include STATUS_LINE
#else
static bool status_on(void) { return false; }
static void status_line(double fps) { (void)fps; }
#endif
static double full_speed = 60.0;

/* ---- where the time goes (DOOM_PROF) ---- */
enum { T_CORE, T_COPY, T_SOUND, T_UPLOAD, T_DRAW, T_STATUS, T_PRESENT, T_IDLE, T_COUNT };
static struct { Uint64 sum, max; unsigned n; } spent[T_COUNT];   /* each has one writer thread */
static unsigned runs, held_back;
static Uint64 inside_run;   /* drawing done within the core's run */

static Uint64 clock_now(void) { return profiling ? SDL_GetPerformanceCounter() : 0; }
static Uint64 clock_add(int what, Uint64 since)
{
   Uint64 now, t;
   if (!profiling)
      return 0;
   now = SDL_GetPerformanceCounter();
   t   = now - since;
   spent[what].sum += t;
   spent[what].n++;
   if (t > spent[what].max)
      spent[what].max = t;
   return now;
}

/* Did it get out?  Errors are counted always, the rest with DOOM_PROF. */
static unsigned upload_failures, swap_failures, gl_errors, looks, looks_changed;
static int drm_fd = -1;
static unsigned drm_crtc, drm_buffer, flips;
static unsigned (*gl_error)(void);

/* The buffer the display controller has been given: 0 = cannot tell */
static unsigned shown_buffer(void)
{
   struct drm_mode_crtc c;
   memset(&c, 0, sizeof c);
   c.crtc_id = drm_crtc;
   return drm_fd >= 0 && !ioctl(drm_fd, DRM_IOCTL_MODE_GETCRTC, &c) && c.mode_valid ? c.fb_id : 0;
}

static void open_display(void)
{
   struct drm_mode_card_res res;
   unsigned ids[8];
   int i;
   if (!profiling || (drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC)) < 0)
      return;
   memset(&res, 0, sizeof res);
   res.crtc_id_ptr = (uintptr_t)ids;
   res.count_crtcs = 8;
   if (!ioctl(drm_fd, DRM_IOCTL_MODE_GETRESOURCES, &res))
      for (i = 0; i < 8 && i < (int)res.count_crtcs; i++)
      {
         drm_crtc = ids[i];
         if ((drm_buffer = shown_buffer()))
            return;
      }
   close(drm_fd);
   drm_fd = -1;
}

/* Once a second, a patch out of the middle of the finished picture */
static void look(void)
{
   static Uint32 last;
   static unsigned before;
   Uint32 now = SDL_GetTicks();
   SDL_Rect r = { 240, 360, 32, 32 };
   Uint32 px[32 * 32];
   unsigned sum = 0, i;
   if (now - last < 1000)
      return;
   last = now;
   memset(px, 0, sizeof px);
   if (SDL_RenderReadPixels(ren, &r, SDL_PIXELFORMAT_ARGB8888, px, 32 * 4))
      return;
   for (i = 0; i < 32 * 32; i++)
      sum = sum * 31 + (px[i] & 0xffffff);
   looks++;
   if (sum && sum != before)
      looks_changed++;
   before = sum;
}

static void swap(void)
{
   unsigned b;
   if (profiling)
   {
      look();
      if (gl_error)
         while (gl_error() && ++gl_errors < 100000)
            ;
   }
   SDL_ClearError();
   SDL_RenderPresent(ren);
   if (*SDL_GetError() && !swap_failures++)
      fprintf(stderr, "showing a frame failed: %s\n", SDL_GetError());
   if (profiling && (b = shown_buffer()) && b != drm_buffer)
   {
      drm_buffer = b;
      flips++;
   }
}

static void print_times(void)
{
   static const char *const names[T_COUNT] = { "core", "copy", "sound-wait", "upload", "draw", "status", "present", "idle" };
   double ms = 1000.0 / SDL_GetPerformanceFrequency();
   int i;
   fprintf(stderr, "times: vsync %s, 565 %d, textures %u, thread %d | runs %u, shown %u, held back %u | average/longest ms:",
         SDL_GetHint(SDL_HINT_RENDER_VSYNC) ? SDL_GetHint(SDL_HINT_RENDER_VSYNC) : "0", direct565, tex_count, threaded,
         runs, spent[T_PRESENT].n, held_back);
   for (i = 0; i < T_COUNT; i++)
      if (spent[i].n)
         fprintf(stderr, " %s %.2f/%.1f", names[i], spent[i].sum * ms / spent[i].n, spent[i].max * ms);
   fprintf(stderr, "\nout: switched to %d of %u frames, picture changed in %u of %u looks | failed: upload %u, swap %u, GL errors %u\n",
         drm_fd < 0 ? -1 : (int)flips, spent[T_PRESENT].n, looks_changed, looks, upload_failures, swap_failures, gl_errors);
}

static void present(void)
{
   static unsigned frame;
   const char *shot = getenv("DOOM_SHOT");
   int every = getenv("DOOM_EVERY") ? atoi(getenv("DOOM_EVERY")) : 60;
   int i;

   Uint64 t = clock_now();

   if (status_on())
      status_line(full_speed);
   t = clock_add(T_STATUS, t);
   if (volume_shown && SDL_GetTicks() - volume_shown < 1500)
      for (i = 0; i < 15; i++)
      {
         SDL_SetRenderDrawColor(ren, i < volume ? 90 : 40, i < volume ? 200 : 40, i < volume ? 90 : 40, 255);
         rect(264 + i * 16, 996, 12, 16);
      }
   if (shot && every > 0 && frame % every == 0)
   {
      SDL_Surface *s = SDL_CreateRGBSurface(0, 1024, 768, 32, 0xff0000, 0xff00, 0xff, 0);
      char path[512];
      snprintf(path, sizeof path, "%s%05u.bmp", shot, frame);
      if (s && !SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_RGB888, s->pixels, s->pitch))
         SDL_SaveBMP(s, path);
      SDL_FreeSurface(s);
   }
   frame++;
   swap();
   clock_add(T_PRESENT, t);
}

static void clear(void)
{
   SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
   SDL_RenderClear(ren);
}

/* ---- picker ---- */
static const struct { const char *file, *title; } titles[] = {
   { "doom.wad", "DOOM" }, { "doom2.wad", "DOOM 2" }, { "tnt.wad", "TNT EVILUTION" },
   { "plutonia.wad", "PLUTONIA" }, { "doom1.wad", "DOOM SHAREWARE" },
   { "freedoom1.wad", "FREEDOOM 1" }, { "freedoom2.wad", "FREEDOOM 2" },
   { "doomdemo.lmp", "DOOM FULL DEMO" } };

static int by_title(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static const char *title_of(const char *file)
{
   static char plain[32];
   size_t i;
   for (i = 0; i < sizeof titles / sizeof *titles; i++)
      if (!strcasecmp(file, titles[i].file))
         return titles[i].title;
   snprintf(plain, sizeof plain, "%.*s", (int)(strlen(file) - 4), file);
   return plain;
}

/* The WAD to play, or a recorded demo (.lmp, name of at most 8 letters: the core
 * plays it over and over with the WAD beside it), or NULL: *none tells an empty folder from a player leaving */
static char *pick_wad(const char *dir, bool *none)
{
   static char *wads[MAX_WADS], path[1024];
   int n = 0, at = 0, i;
   struct dirent64 *e;
   DIR *d = opendir(dir);
   while (d && n < MAX_WADS && (e = readdir64(d)))
   {
      size_t l = strlen(e->d_name);
      if (l > 4 && e->d_name[0] != '.' && (!strcasecmp(e->d_name + l - 4, ".wad")
               || !strcasecmp(e->d_name + l - 4, ".lmp")))
         wads[n++] = strdup(e->d_name);
   }
   if (d)
      closedir(d);
   *none = n == 0;
   if (!n)
   {
      Uint32 t = SDL_GetTicks();
      while (SDL_GetTicks() - t < 8000 && !read_input())
      {
         clear();
         SDL_SetRenderDrawColor(ren, 220, 60, 40, 255);
         text("PUT YOUR WAD FILES", 96, 440, 8);
         text("IN THE WAD FOLDER", 112, 500, 8);
         present();
         SDL_Delay(30);
      }
      return NULL;
   }
   qsort(wads, n, sizeof *wads, by_title);
   while (n > 1)
   {
      if (read_input())
         return NULL;
      if (pressed[K_UP])
         at = (at + n - 1) % n;
      if (pressed[K_DOWN])
         at = (at + 1) % n;
      if (pressed[K_1])   /* not 2P: 1P + 2P leaves */
         break;
      clear();
      for (i = 0; i < n; i++)
      {
         int y = 512 - n * 40 + i * 80;
         if (i == at)
         {
            SDL_SetRenderDrawColor(ren, 150, 20, 10, 255);
            rect(64, y - 16, 640, 72);
         }
         SDL_SetRenderDrawColor(ren, i == at ? 255 : 150, i == at ? 230 : 130, i == at ? 180 : 110, 255);
         text(title_of(wads[i]), 104, y, 8);
      }
      present();
      SDL_Delay(16);
   }
   snprintf(path, sizeof path, "%s/%s", dir, wads[at]);
   return path;
}

/* ---- the core's side ---- */
static void core_log(enum retro_log_level level, const char *f, ...)
{
   char line[512];
   va_list a;
   va_start(a, f);
   vsnprintf(line, sizeof line, f, a);
   va_end(a);
   if (level >= RETRO_LOG_WARN || !strncmp(line, "Demo:", 5))
      fputs(line, stderr);
}

static bool core_env(unsigned cmd, void *data)
{
   int i;
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
         ((struct retro_log_callback *)data)->log = core_log;
         return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
         *(const char **)data = save_dir;
         return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
         return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
      case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
         return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
         for (i = 0; options[i][0]; i++)
            if (!strcmp(((struct retro_variable *)data)->key, options[i][0]))
            {
               ((struct retro_variable *)data)->value = options[i][1];
               return true;
            }
         return false;
      case RETRO_ENVIRONMENT_SHUTDOWN:
         quit_game = true;
         return true;
   }
   return false;
}

/* SDL 2.0.7 has no 16-bit textures on OpenGL ES and converts every pixel on
 * the CPU.  Give the texture 16-bit storage and fill it ourselves. */
static void (*gl_image)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static void (*gl_subimage)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
static void (*gl_store)(unsigned, int);

static bool make_565(SDL_Texture *t, unsigned w, unsigned h)
{
   bool ok;
   int i;
   if (!t)
      return false;
   gl_image    = (__typeof__(gl_image))SDL_GL_GetProcAddress("glTexImage2D");
   gl_subimage = (__typeof__(gl_subimage))SDL_GL_GetProcAddress("glTexSubImage2D");
   gl_store    = (__typeof__(gl_store))SDL_GL_GetProcAddress("glPixelStorei");
   gl_error    = (__typeof__(gl_error))SDL_GL_GetProcAddress("glGetError");
   if (!gl_image || !gl_subimage || !gl_store || !gl_error || SDL_GL_BindTexture(t, NULL, NULL) < 0)
      return false;
   for (i = 0; i < 8 && gl_error(); i++)
      ;
   gl_image(0x0DE1, 0, 0x1907, w, h, 0, 0x1907, 0x8363, NULL);   /* 2D, RGB, 5_6_5 */
   ok = gl_error() == 0;
   SDL_GL_UnbindTexture(t);
   return ok;
}

static void make_textures(unsigned w, unsigned h)
{
   unsigned i;
   for (;;)
   {
      bool ok = true;
      for (i = 0; i < tex_count; i++)
      {
         if (tex[i])
            SDL_DestroyTexture(tex[i]);
         tex[i] = direct565 ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h)
                            : SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, w, h);
         if (direct565 && !make_565(tex[i], w, h))
            ok = false;
         if (tex[i])
            SDL_SetTextureBlendMode(tex[i], SDL_BLENDMODE_NONE);
      }
      if (ok)
         break;
      fprintf(stderr, "no 16-bit textures, SDL converts\n");
      direct565 = false;
   }
   tex_w = w;
   tex_h = h;
}

/* pixels: rows of w, without gaps */
static void show(const uint16_t *pixels, unsigned w, unsigned h)
{
   SDL_Rect d;
   Uint64 t = clock_now();
   if (!tex[0] || w != tex_w || h != tex_h)
      make_textures(w, h);
   tex_at = (tex_at + 1) % tex_count;
   if (!tex[tex_at])
      return;
   if (!direct565)
   {
      if (SDL_UpdateTexture(tex[tex_at], NULL, pixels, w * 2))
         upload_failures++;
   }
   else if (!SDL_GL_BindTexture(tex[tex_at], NULL, NULL))
   {
      gl_store(0x0CF5, 1);
      gl_subimage(0x0DE1, 0, 0, 0, w, h, 0x1907, 0x8363, pixels);
      SDL_GL_UnbindTexture(tex[tex_at]);
   }
   else
      upload_failures++;
   t = clock_add(T_UPLOAD, t);
   /* full width, height from the aspect ratio, against the top */
   d.w = 768;
   d.h = (int)(768 / aspect + 0.5f);
   if (d.h > 1024)
      d.h = 1024;
   d.x = (d.h - d.w) / 2;
   d.y = (768 - d.h) / 2;
   clear();
   SDL_SetTextureColorMod(tex[tex_at], picture_level, picture_level, picture_level);
   SDL_RenderCopyEx(ren, tex[tex_at], NULL, &d, 270.0, NULL, SDL_FLIP_NONE);
   clock_add(T_DRAW, t);
   present();
   SDL_AtomicAdd(&shown, 1);
}

/* Three pictures: the core fills one, one is the newest finished, the drawing
 * thread holds one.  Nobody waits; a picture that comes too soon is replaced. */
static struct { uint16_t *pixels; unsigned w, h, size; } box[3];
static int filling, newest = 1, drawing = 2;
static bool fresh, stop_drawing;
static SDL_mutex *box_lock;
static SDL_cond  *box_filled;
static SDL_Thread *drawer;
static SDL_GLContext context;
static int drawer_state;   /* 0 = starting, 1 = has the context, -1 = could not get it */

static void fill(int i, const void *data, unsigned w, unsigned h, size_t pitch)
{
   unsigned y;
   if (box[i].size < w * h * 2)
   {
      free(box[i].pixels);
      box[i].size   = w * h * 2;
      box[i].pixels = malloc(box[i].size);
      if (!box[i].pixels)
         box[i].size = 0;
   }
   box[i].w = box[i].size ? w : 0;
   box[i].h = h;
   for (y = 0; y < h && box[i].w; y++)
      memcpy(box[i].pixels + y * w, (const char *)data + y * pitch, w * 2);
}

static int draw_loop(void *unused)
{
   int rc = context ? SDL_GL_MakeCurrent(win, context) : 0;
   (void)unused;
   if (rc)
      fprintf(stderr, "drawing thread: %s\n", SDL_GetError());
   SDL_LockMutex(box_lock);
   drawer_state = rc ? -1 : 1;
   SDL_CondSignal(box_filled);
   SDL_UnlockMutex(box_lock);
   if (rc)
      return 1;
   for (;;)
   {
      Uint64 t = clock_now();
      int i;
      SDL_LockMutex(box_lock);
      while (!fresh && !stop_drawing)
         SDL_CondWait(box_filled, box_lock);
      if (stop_drawing)
         break;
      i = newest;
      newest  = drawing;
      drawing = i;
      fresh   = false;
      SDL_UnlockMutex(box_lock);
      clock_add(T_IDLE, t);
      if (box[i].w)
         show(box[i].pixels, box[i].w, box[i].h);
   }
   SDL_UnlockMutex(box_lock);
   if (context)
      SDL_GL_MakeCurrent(win, NULL);
   return 0;
}

/* A GL context belongs to one thread at a time.  The renderer of SDL 2.0.7
 * remembers the current one in a plain variable, not per thread, so it never
 * notices that another thread is drawing: hand the context over by hand. */
static void start_drawer(void)
{
   if (!threaded)
      return;
   context    = SDL_GL_GetCurrentContext();
   box_lock   = SDL_CreateMutex();
   box_filled = SDL_CreateCond();
   if (context)
      SDL_GL_MakeCurrent(win, NULL);
   if (box_lock && box_filled && (drawer = SDL_CreateThread(draw_loop, "draw", NULL)))
   {
      SDL_LockMutex(box_lock);
      while (!drawer_state)
         SDL_CondWait(box_filled, box_lock);
      SDL_UnlockMutex(box_lock);
      if (drawer_state > 0)
         return;
      SDL_WaitThread(drawer, NULL);
      drawer = NULL;
   }
   fprintf(stderr, "no drawing thread, drawing in turn\n");
   threaded = false;
   if (context)
      SDL_GL_MakeCurrent(win, context);
}

static void stop_drawer(void)
{
   if (!drawer)
      return;
   SDL_LockMutex(box_lock);
   stop_drawing = true;
   SDL_CondSignal(box_filled);
   SDL_UnlockMutex(box_lock);
   SDL_WaitThread(drawer, NULL);
   drawer = NULL;
   if (context)
      SDL_GL_MakeCurrent(win, context);
}

static void core_video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   static int skipped;
   Uint64 t = clock_now();
   int i;
   if (!data)
      return;   /* the same picture again */
   if (drawer)
   {
      fill(filling, data, w, h, pitch);
      SDL_LockMutex(box_lock);
      if (fresh)
         held_back++;
      i = newest;
      newest  = filling;
      filling = i;
      fresh   = true;
      SDL_CondSignal(box_filled);
      SDL_UnlockMutex(box_lock);
      clock_add(T_COPY, t);
   }
   /* Without the thread, showing a frame waits for the panel, which is a
    * little slower than 60 Hz: when sound is about to run out, skip a frame,
    * never more than two in a row, and catch up. */
   else if (speaker && playing && SDL_GetQueuedAudioSize(speaker) < queue_low && skipped < 2)
   {
      skipped++;
      held_back++;
   }
   else
   {
      skipped = 0;
      if (pitch == w * 2)
         show(data, w, h);
      else
      {
         fill(0, data, w, h, pitch);
         if (box[0].w)
            show(box[0].pixels, w, h);
      }
   }
   if (profiling)
      inside_run += SDL_GetPerformanceCounter() - t;
}

static size_t core_audio(const int16_t *samples, size_t frames)
{
   if (!speaker)
      return frames;
   SDL_QueueAudio(speaker, samples, (Uint32)(frames * 4));
   if (!playing && SDL_GetQueuedAudioSize(speaker) >= queue_high)
   {
      SDL_PauseAudioDevice(speaker, 0);
      playing = true;
   }
   return frames;
}
static void core_audio1(int16_t l, int16_t r) { int16_t s[2]; s[0] = l; s[1] = r; core_audio(s, 1); }
static void core_poll(void) { }
static int16_t core_input(unsigned port, unsigned device, unsigned index, unsigned id)
{
   unsigned mask = 0;
   int i;
   if (port || device != RETRO_DEVICE_JOYPAD)
      return 0;
   for (i = 0; i < K_COUNT; i++)
      if (held[i])
         mask |= 1u << pad[i];
   return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)mask : (int16_t)(mask >> id & 1);
}

#define SYM(name) \
   __typeof__(&name) p_##name = (__typeof__(&name))dlsym(core, #name); \
   if (!p_##name) { fprintf(stderr, "the core has no %s\n", #name); return 4; }

static int play(void *core, const char *wad)
{
   struct retro_game_info game;
   struct retro_system_av_info av;
   SDL_AudioSpec want;
   Uint64 tick, next;
   Uint32 second, total = 0, seconds = 0, worst = 0;
   SYM(retro_set_environment) SYM(retro_set_video_refresh) SYM(retro_set_audio_sample)
   SYM(retro_set_audio_sample_batch) SYM(retro_set_input_poll) SYM(retro_set_input_state)
   SYM(retro_init) SYM(retro_load_game) SYM(retro_get_system_av_info)
   SYM(retro_run) SYM(retro_unload_game) SYM(retro_deinit)

   p_retro_set_environment(core_env);
   p_retro_set_video_refresh(core_video);
   p_retro_set_audio_sample(core_audio1);
   p_retro_set_audio_sample_batch(core_audio);
   p_retro_set_input_poll(core_poll);
   p_retro_set_input_state(core_input);
   p_retro_init();
   memset(&game, 0, sizeof game);
   game.path = wad;
   if (!p_retro_load_game(&game))
   {
      fprintf(stderr, "cannot load %s\n", wad);
      p_retro_deinit();
      return 5;
   }
   memset(&av, 0, sizeof av);
   p_retro_get_system_av_info(&av);
   aspect = av.geometry.aspect_ratio > 0 ? av.geometry.aspect_ratio : 4.0f / 3.0f;
   rate   = (unsigned)av.timing.sample_rate;
   full_speed = av.timing.fps > 1 ? av.timing.fps : 60.0;
   fprintf(stderr, "%ux%u, %.2f frames/s, %u Hz\n", av.geometry.base_width, av.geometry.base_height, av.timing.fps, rate);

   memset(&want, 0, sizeof want);
   want.freq     = (int)rate;
   want.format   = AUDIO_S16LSB;
   want.channels = 2;
   want.samples  = 512;
   queue_high = rate * 4 / 1000 * 60;   /* 60 ms */
   queue_low  = rate * 4 / 1000 * 25;
   if (SDL_InitSubSystem(SDL_INIT_AUDIO) || !(speaker = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0)))
      fprintf(stderr, "no sound: %s\n", SDL_GetError());

   tick = (Uint64)(SDL_GetPerformanceFrequency() / av.timing.fps);
   next = SDL_GetPerformanceCounter();
   second = SDL_GetTicks();
   SDL_AtomicSet(&shown, 0);
   memset(spent, 0, sizeof spent);   /* not the picker's frames */
   open_display();
   flips = looks = looks_changed = gl_errors = 0;
   start_drawer();
   while (!quit_game && !read_input())
   {
      Uint32 ms;
      Uint64 t = clock_now();
      inside_run = 0;
      p_retro_run();
      runs++;
      t = clock_add(T_CORE, t + inside_run);   /* its own work only */
      if ((ms = SDL_GetTicks() - second) >= 1000)
      {
         unsigned n = SDL_AtomicSet(&shown, 0), fps = n * 1000 / ms;
         if (!seconds || fps < worst)
            worst = fps;
         total += n;
         seconds++;
         second += ms;
      }
      if (speaker)   /* sound sets the speed */
         while (SDL_GetQueuedAudioSize(speaker) > queue_high && playing)
            SDL_Delay(1);
      else
      {
         next += tick;
         while ((Sint64)(next - SDL_GetPerformanceCounter()) > 0)
            SDL_Delay(1);
      }
      clock_add(T_SOUND, t);
   }
   stop_drawer();
   if (speaker)
      SDL_CloseAudioDevice(speaker);
   p_retro_unload_game();
   p_retro_deinit();
   if (seconds)
      fprintf(stderr, "shown: %.1f frames/s on average, %u in the worst second, %u s\n", (double)total / seconds, worst, seconds);
   if (profiling)
      print_times();
   sync();
   return 0;
}

static int setting(const char *name, int low, int high, int normal)
{
   const char *e = getenv(name);
   int n = e && *e ? atoi(e) : normal;
   return n < low || n > high ? normal : n;
}

static void set_option(const char *key, const char *value)
{
   int i;
   for (i = 0; options[i][0]; i++)
      if (!strcmp(options[i][0], key))
         options[i][1] = value;
}

int main(int argc, char **argv)
{
   void *core;
   char *wad;
   bool none;
   int rc;

   if (argc != 4)
   {
      fprintf(stderr, "usage: doomboot CORE WADDIR SAVEDIR\n");
      return 2;
   }
   save_dir = argv[3];
   SDL_LogSetAllPriority(SDL_LOG_PRIORITY_WARN);   /* SDL has a line for every cabinet button */
   direct565 = setting("DOOM_565", 0, 1, 1);
   tex_count = setting("DOOM_TEX", 1, 3, 3);
   threaded  = setting("DOOM_THREAD", 0, 1, 1);
   profiling = setting("DOOM_PROF", 0, 1, 0);
   if (!setting("DOOM_MAPHALF", 0, 1, 1))
      set_option("prboom-map_half_rate", "disabled");
   if (setting("DOOM_RES", 320, 384, 384) < 384)
      set_option("prboom-resolution", "320x200");
   if (profiling)
      set_option("prboom-profile", "enabled");
   SDL_SetHint(SDL_HINT_RENDER_VSYNC, setting("DOOM_VSYNC", 0, 1, 1) ? "1" : "0");
   if (SDL_Init(SDL_INIT_VIDEO)
         || !(win = SDL_CreateWindow("DOOM", 0, 0, 1024, 768, SDL_WINDOW_FULLSCREEN_DESKTOP))
         || (!(ren = SDL_CreateRenderer(win, -1, 0))
            && (!SDL_SetHint(SDL_HINT_RENDER_VSYNC, "0") || !(ren = SDL_CreateRenderer(win, -1, 0)))))
   {
      fprintf(stderr, "no picture: %s\n", SDL_GetError());
      return 3;
   }
   SDL_ShowCursor(0);
   open_input();
   if (input_fd < 0)
      fprintf(stderr, "no buttons found\n");
   read_volume();

   if (!(wad = pick_wad(argv[2], &none)))
      rc = none ? 6 : 9;
   else if (!(core = dlopen(argv[1], RTLD_NOW)))
   {
      fprintf(stderr, "%s\n", dlerror());
      rc = 4;
   }
   else
      rc = play(core, wad);

   SDL_DestroyRenderer(ren);   /* and its textures */
   SDL_DestroyWindow(win);
   SDL_Quit();
   return rc;
}
