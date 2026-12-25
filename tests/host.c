/* Tiny headless libretro host: runs a core for a number of frames, presses
 * buttons at exact frames and saves frames as PPM.
 *
 *   host CORE WAD SAVEDIR SCRIPT OUTPREFIX FRAMES
 *
 * SCRIPT lines:  FROM TO BUTTON    hold BUTTON for frames FROM..TO-1
 *                FRAME shot        save that frame
 * HOST_LOG=1 shows what the core has to say.
 * Options come from the environment as OPT="key=value;key=value". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <dlfcn.h>
#include "libretro.h"

static const char *names[] = {"b","y","select","start","up","down","left","right","a","x","l","r"};
static struct { int from, to, id; } ev[256];
static int nev, shots[256], nshots, frame;
static char opt[1024], val[128];
static const char *savedir, *prefix;

static void logger(enum retro_log_level l, const char *f, ...)
{ va_list a; if (l < (getenv("HOST_LOG") ? RETRO_LOG_INFO : RETRO_LOG_WARN)) return; va_start(a, f); vfprintf(stderr, f, a); va_end(a); }

static bool env(unsigned cmd, void *d)
{
   switch (cmd)
   {
      case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback*)d)->log = logger; return true;
      case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
      case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char**)d = savedir; return true;
      case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(enum retro_pixel_format*)d == RETRO_PIXEL_FORMAT_RGB565;
      case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
      case RETRO_ENVIRONMENT_GET_VARIABLE:
      {
         struct retro_variable *v = d; char key[128]; const char *p; size_t n;
         snprintf(key, sizeof key, ";%s=", v->key);
         if (!(p = strstr(opt, key))) return false;
         p += strlen(key); n = strcspn(p, ";"); if (n >= sizeof val) n = sizeof val - 1;
         memcpy(val, p, n); val[n] = 0; v->value = val; return true;
      }
   }
   return false;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
   int i; unsigned x, y; char path[512]; FILE *f;
   for (i = 0; i < nshots && shots[i] != frame; i++);
   if (i == nshots || !data) return;
   snprintf(path, sizeof path, "%s%05d.ppm", prefix, frame);
   if (!(f = fopen(path, "wb"))) return;
   fprintf(f, "P6\n%u %u\n255\n", w, h);
   for (y = 0; y < h; y++)
      for (x = 0; x < w; x++)
      {
         unsigned p = ((const unsigned short*)((const char*)data + y * pitch))[x];
         fputc((p >> 11) * 255 / 31, f); fputc((p >> 5 & 63) * 255 / 63, f); fputc((p & 31) * 255 / 31, f);
      }
   fclose(f);
}
static void audio1(int16_t l, int16_t r) { }
static size_t audio(const int16_t *d, size_t n) { return n; }
static void poll(void) { }
static int16_t input(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
   int i; unsigned m = 0;
   if (port || dev != RETRO_DEVICE_JOYPAD) return 0;
   for (i = 0; i < nev; i++) if (frame >= ev[i].from && frame < ev[i].to) m |= 1u << ev[i].id;
   return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)m : (m >> id) & 1;
}
#define SYM(t, n) __typeof__((t)0) n = (t)dlsym(so, #n); if (!n) { fprintf(stderr, "no %s\n", #n); return 2; }
int main(int c, char **v)
{
   struct retro_game_info g = {0}; char line[256]; FILE *f; void *so; int total;
   if (c != 7) { fprintf(stderr, "usage: host CORE WAD SAVEDIR SCRIPT OUTPREFIX FRAMES\n"); return 2; }
   savedir = v[3]; prefix = v[5]; total = atoi(v[6]);
   snprintf(opt, sizeof opt, ";%s", getenv("OPT") ? getenv("OPT") : "");
   if (!(f = fopen(v[4], "r"))) { perror(v[4]); return 2; }
   while (fgets(line, sizeof line, f))
   {
      int a, b, i; char n[32];
      if (sscanf(line, "%d %d %31s", &a, &b, n) == 3)
      {
         for (i = 0; i < 12 && strcmp(n, names[i]); i++);
         if (i == 12 || nev == 256) { fprintf(stderr, "bad line: %s", line); return 2; }
         ev[nev].from = a; ev[nev].to = b; ev[nev++].id = i;
      }
      else if (sscanf(line, "%d %31s", &a, n) == 2 && !strcmp(n, "shot") && nshots < 256) shots[nshots++] = a;
   }
   fclose(f);
   if (!(so = dlopen(v[1], RTLD_NOW))) { fprintf(stderr, "%s\n", dlerror()); return 2; }
   {
      typedef void (*V)(void);
      SYM(void (*)(retro_environment_t), retro_set_environment) SYM(void (*)(retro_video_refresh_t), retro_set_video_refresh)
      SYM(void (*)(retro_audio_sample_t), retro_set_audio_sample) SYM(void (*)(retro_audio_sample_batch_t), retro_set_audio_sample_batch)
      SYM(void (*)(retro_input_poll_t), retro_set_input_poll) SYM(void (*)(retro_input_state_t), retro_set_input_state)
      SYM(V, retro_init) SYM(V, retro_run) SYM(V, retro_unload_game) SYM(V, retro_deinit)
      SYM(bool (*)(const struct retro_game_info*), retro_load_game)
      retro_set_environment(env); retro_set_video_refresh(video); retro_set_audio_sample(audio1);
      retro_set_audio_sample_batch(audio); retro_set_input_poll(poll); retro_set_input_state(input);
      retro_init(); g.path = v[2];
      if (!retro_load_game(&g)) { fprintf(stderr, "load failed\n"); return 1; }
      for (frame = 0; frame < total; frame++) retro_run();
      retro_unload_game(); retro_deinit();
   }
   return 0;
}
