/*
 * SPDX-License-Identifier: MIT
 * BloodRose off-screen demo for the Mesa 22.1.7 OSMesa frontend + Zink.
 * This translation unit supplies the frontend's ONLY screen factory.
 * No display, driver overrides, image input or device files are required.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "GL/osmesa.h"
#include "pipe/p_screen.h"
#include "zink/zink_public.h"

enum { SIDE = 64, CHANNELS = 4, PIXELS = SIDE * SIDE };
static const GLubyte palette[4][4] = {
   { 0x03, 0x01, 0x00, 0xff }, { 0x80, 0x32, 0x19, 0xff },
   { 0xe9, 0x78, 0x39, 0xff }, { 0xf2, 0xe6, 0xdf, 0xff },
};
static GLubyte surface[PIXELS][CHANNELS], pixels[PIXELS][CHANNELS];

struct pipe_screen *osmesa_create_screen(void);

struct pipe_screen *
osmesa_create_screen(void)
{
   struct pipe_screen *screen = zink_create_screen(NULL, NULL);
   /* OSMesa 22.1.7 assumes its screen factory cannot fail. Stop here on error. */
   if (!screen) {
      fputs("stage=screen result=failed\n", stderr);
      exit(2);
   }

   unsigned vendor = screen->get_param(screen, PIPE_CAP_VENDOR_ID);
   unsigned device = screen->get_param(screen, PIPE_CAP_DEVICE_ID);
   const char *name = screen->get_name(screen);
   printf("stage=screen vendor=0x%04x device=0x%08x name=%s\n",
          vendor, device, name ? name : "(unknown)");
   if (vendor != 0x1010 || device != 0x24208504 ||
       !screen->get_param(screen, PIPE_CAP_UMA) || !name ||
       !strstr(name, "PowerVR Rogue GM9446")) {
      fputs("result=unexpected_device\n", stderr);
      screen->destroy(screen);
      exit(3);
   }
   return screen;
}

static unsigned
quadrant(unsigned x, unsigned y)
{
   return (x >= SIDE / 2) + 2 * (y >= SIDE / 2);
}

static bool
draw(unsigned frame)
{
   /* Each rectangle consists of two triangles. The clear color is deliberately
    * absent from the palette so a dropped draw cannot satisfy the readback. */
   glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glBegin(GL_TRIANGLES);
   for (unsigned q = 0; q < 4; ++q) {
      GLfloat x = (GLfloat)(q & 1) - 1.0f;
      GLfloat y = (GLfloat)(q >> 1) - 1.0f;
      glColor4ubv(palette[(q + frame) % 4]);
      glVertex2f(x, y);
      glVertex2f(x + 1, y);
      glVertex2f(x + 1, y + 1);
      glVertex2f(x, y);
      glVertex2f(x + 1, y + 1);
      glVertex2f(x, y + 1);
   }
   glEnd();
   glFinish();
   memset(pixels, 0x55, sizeof(pixels));
   glReadPixels(0, 0, SIDE, SIDE, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
   GLenum err = glGetError();
   if (err != GL_NO_ERROR) {
      fprintf(stderr, "stage=readback frame=%u gl_error=0x%x\n", frame, err);
      return false;
   }

   unsigned mismatches = 0, rows = 0, max_delta = 0, front_errors = 0;
   uint64_t row_mask = 0, cols = 0;
   unsigned errors_by_quadrant[4] = { 0 };
   for (unsigned i = 0; i < PIXELS; ++i) {
      unsigned q = quadrant(i % SIDE, i / SIDE);
      const GLubyte *ref = palette[(q + frame) % 4];
      if (memcmp(surface[i], ref, 4) != 0)
         ++front_errors;
      unsigned delta = 0;
      for (unsigned k = 0; k < CHANNELS; ++k) {
         unsigned channel = abs((int)pixels[i][k] - ref[k]);
         if (channel > delta)
            delta = channel;
      }
      if (delta > max_delta)
         max_delta = delta;
      if (delta != 0) {
         if (mismatches < 4)
            printf("sample=(%u,%u) rgba=%02x%02x%02x%02x expected=%02x%02x%02x%02x\n",
                   i % SIDE, i / SIDE, pixels[i][0], pixels[i][1], pixels[i][2], pixels[i][3],
                   ref[0], ref[1], ref[2], ref[3]);
         ++mismatches;
         ++errors_by_quadrant[q];
         row_mask |= UINT64_C(1) << (i / SIDE);
         cols |= UINT64_C(1) << (i % SIDE);
      }
   }
   rows = __builtin_popcountll(row_mask);
   printf("stage=readback frame=%u pixels=%d mismatches=%u max_delta=%u front_errors=%u\n",
          frame, PIXELS, mismatches, max_delta, front_errors);
   if (mismatches)
      printf("bad_rows=%u bad_cols=%u by_quadrant=%u,%u,%u,%u rows=%016llx cols=%016llx\n",
             rows, __builtin_popcountll(cols), errors_by_quadrant[0], errors_by_quadrant[1],
             errors_by_quadrant[2], errors_by_quadrant[3],
             (unsigned long long)row_mask, (unsigned long long)cols);
   return mismatches == 0 && front_errors == 0;
}

int
main(void)
{
   setvbuf(stdout, NULL, _IONBF, 0);
   setenv("GALLIUM_THREAD", "0", 1);
   puts("stage=start frontend=osmesa driver=zink mesa=22.1.7");
   OSMesaContext ctx = OSMesaCreateContextExt(OSMESA_RGBA, 0, 0, 0, NULL);
   if (!ctx || !OSMesaMakeCurrent(ctx, surface, GL_UNSIGNED_BYTE, SIDE, SIDE)) {
      fputs("stage=context result=failed\n", stderr);
      if (ctx)
         OSMesaDestroyContext(ctx);
      return 4;
   }
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   printf("stage=context renderer=%s version=%s\n",
          renderer ? renderer : "(null)", version ? version : "(null)");
   if (!renderer || !strstr(renderer, "zink") || !strstr(renderer, "GM9446")) {
      OSMesaDestroyContext(ctx);
      return 5;
   }
   glViewport(0, 0, SIDE, SIDE);
   glDisable(GL_DITHER);
   const bool frame0 = draw(0);
   const bool frame1 = draw(1);
   const bool ok = frame0 && frame1;
   OSMesaDestroyContext(ctx);
   puts(ok ? "result=gm9446_zink_readback_ok" : "result=draw_failed");
   return ok ? 0 : 6;
}
