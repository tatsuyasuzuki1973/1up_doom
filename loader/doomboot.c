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
#include <SDL2/SDL.h>
#include "libretro.h"

#define VOLUME_FILE "/data/spk_volume"
#define VOLUME_SYS  "/sys/devices/platform/uart-keys/scaled"
#define MAX_WADS 12

static const char *options[][2] = {
   { "prboom-two_buttons", "enabled" },
   { "prboom-map_panel",   "enabled" },
   { "prboom-mmap_wads",   "enabled" },   /* 128 MB of RAM: page the WAD in */
   { NULL, NULL }
};

static SDL_Renderer *ren;
static SDL_Texture  *tex;
static unsigned tex_w, tex_h;
static float aspect;
static SDL_AudioDeviceID speaker;
static bool playing, quit_game;
static unsigned rate, queue_low, queue_high;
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

static void present(void)
{
   static unsigned frame;
   const char *shot = getenv("DOOM_SHOT");
   int every = getenv("DOOM_EVERY") ? atoi(getenv("DOOM_EVERY")) : 60;
   int i;

   if (status_on())
      status_line(full_speed);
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
   SDL_RenderPresent(ren);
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
   { "freedoom1.wad", "FREEDOOM 1" }, { "freedoom2.wad", "FREEDOOM 2" } };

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

/* The WAD to play, or NULL: *none tells an empty folder from a player leaving */
static char *pick_wad(const char *dir, bool *none)
{
   static char *wads[MAX_WADS], path[1024];
   int n = 0, at = 0, i;
   struct dirent64 *e;
   DIR *d = opendir(dir);
   while (d && n < MAX_WADS && (e = readdir64(d)))
   {
      size_t l = strlen(e->d_name);
      if (l > 4 && e->d_name[0] != '.' && !strcasecmp(e->d_name + l - 4, ".wad"))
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
   va_list a;
   if (level < RETRO_LOG_WARN)
      return;
   va_start(a, f);
   vfprintf(stderr, f, a);
   va_end(a);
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

static void core_video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   static int skipped;
   SDL_Rect d;
   /* The panel is a little slower than 60 Hz and showing a frame waits for
    * it: when sound is about to run out, skip a frame, never more than two
    * in a row, and catch up. */
   if (speaker && playing && SDL_GetQueuedAudioSize(speaker) < queue_low && skipped < 2)
   {
      skipped++;
      return;
   }
   skipped = 0;
   if (data && (!tex || w != tex_w || h != tex_h))
   {
      if (tex)
         SDL_DestroyTexture(tex);
      tex   = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, w, h);
      tex_w = w;
      tex_h = h;
   }
   if (!tex)
      return;
   if (data)
      SDL_UpdateTexture(tex, NULL, data, (int)pitch);
   /* full width, height from the aspect ratio, against the top */
   d.w = 768;
   d.h = (int)(768 / aspect + 0.5f);
   if (d.h > 1024)
      d.h = 1024;
   d.x = (d.h - d.w) / 2;
   d.y = (768 - d.h) / 2;
   clear();
   SDL_RenderCopyEx(ren, tex, NULL, &d, 270.0, NULL, SDL_FLIP_NONE);
   present();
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
   while (!quit_game && !read_input())
   {
      p_retro_run();
      if (speaker)   /* sound sets the speed */
         while (SDL_GetQueuedAudioSize(speaker) > queue_high && playing)
            SDL_Delay(1);
      else
      {
         next += tick;
         while ((Sint64)(next - SDL_GetPerformanceCounter()) > 0)
            SDL_Delay(1);
      }
   }
   if (speaker)
      SDL_CloseAudioDevice(speaker);
   p_retro_unload_game();
   p_retro_deinit();
   sync();
   return 0;
}

int main(int argc, char **argv)
{
   SDL_Window *win;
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
   if (SDL_Init(SDL_INIT_VIDEO)
         || !(win = SDL_CreateWindow("DOOM", 0, 0, 1024, 768, SDL_WINDOW_FULLSCREEN_DESKTOP))
         || !(ren = SDL_CreateRenderer(win, -1, 0)))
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

   if (tex)
      SDL_DestroyTexture(tex);
   SDL_DestroyRenderer(ren);
   SDL_DestroyWindow(win);
   SDL_Quit();
   return rc;
}
