/* SPDX-License-Identifier: MIT
 * Regression test for the app renderer with our own off-display window.
 * An optional PNG contains only pixels produced by this test.
 */
#include "rose_scene.h"
#include "rose_clock.h"
#include <errno.h>
#include <GLES2/gl2.h>
#include <arpa/inet.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { WIDTH = 1080, HEIGHT = 2400, FRAMES = 60, SAMPLES = 5 };
static void check_pixels(const void *, unsigned, unsigned, unsigned *);
#include "../demo/rose_window.h"
#include "rose_sustain.h"

static char output[PATH_MAX];
static uint32_t centers[SAMPLES], borders[SAMPLES];
static unsigned samples, warm0;
static uint32_t rejected;

static int
chunk(FILE *fp, const char *name, const uint8_t *p, uint32_t len)
{
   uint32_t size = htonl(len);
   uLong crc = crc32(0L,(const Bytef *)name,4);
   if (len)
      crc = crc32(crc,p,len);
   uint32_t sum = htonl(crc);
   return fwrite(&size,4,1,fp) && fwrite(name,4,1,fp) &&
          (!len || fwrite(p,len,1,fp)) && fwrite(&sum,4,1,fp);
}

static int
save_png(const uint8_t *pixels, unsigned stride)
{
   const uint8_t magic[] = {137,80,78,71,13,10,26,10};
   uint8_t header[] = {0,0,WIDTH>>8,WIDTH&255,0,0,HEIGHT>>8,HEIGHT&255,8,6,0,0,0};
   size_t pitch = WIDTH*4+1;
   uLongf bytes = pitch*HEIGHT, capacity = compressBound(bytes);
   uint8_t *rows = malloc(bytes), *data = malloc(capacity);
   int ok = 0;
   if (!rows || !data)
      goto done;
   for (unsigned y = 0; y < HEIGHT; ++y) {
      const uint8_t *src = pixels + (size_t)y*stride*4;
      uint8_t *dst = rows + y*pitch;
      *dst++ = 1; /* PNG Sub, four bytes per pixel */
      for (unsigned x = 0; x < WIDTH*4; ++x)
         dst[x] = src[x] - (x < 4 ? 0 : src[x-4]);
   }
   if (compress2(data,&capacity,rows,bytes,3) != Z_OK)
      goto done;
   FILE *fp = fopen(output,"wbx");
   if (!fp)
      goto done;
   ok = fwrite(magic,sizeof(magic),1,fp) && chunk(fp,"IHDR",header,sizeof(header)) &&
        chunk(fp,"IDAT",data,capacity) && chunk(fp,"IEND",NULL,0);
   if (fclose(fp))
      ok = 0;
done:
   free(rows);
   free(data);
   return ok;
}

static void
check_pixels(const void *memory, unsigned stride, unsigned frame, unsigned *bad)
{
   if (sustained) {
      check_checkpoint(memory,stride,frame,bad);
      return;
   }
   uint32_t center = 0, border = 0;
   unsigned warm = 0, cream = 0, alpha = 0;
   for (unsigned y = 0; y < HEIGHT; ++y) {
      const uint8_t *row = (const uint8_t *)memory + (size_t)y*stride*4;
      if (y >= 900 && y < 1500)
         center = crc32(center,row+240*4,600*4);
      if (y < 600 || y >= 1800)
         border = crc32(border,row,WIDTH*4);
      for (unsigned x = 0; x < WIDTH; ++x) {
         const uint8_t *p = row+x*4;
         if (p[3] != 255)
            ++alpha;
         if (y >= 900 && y < 1500 && x >= 240 && x < 840 &&
             p[0] > 100 && p[0] > p[1]*3/2 && p[1] > p[2])
            ++warm;
         if (y < 600 && p[0] > 215 && p[1] > 200 && p[2] > 190)
            ++cream;
      }
   }
   if (frame > FRAMES) {
      int blank = frame == FRAMES+1, reset = frame == FRAMES+3;
      const char *mode = blank ? "never" : reset ? "recreated" : frame == FRAMES+2 ? "always" : "moving";
      printf("stage=control mode=%s center=%08" PRIx32 " border=%08" PRIx32
             " warm=%u alpha_errors=%u\n",mode,center,border,warm,alpha);
      if (alpha || border != borders[0] || samples != SAMPLES)
         ++*bad;
      if (blank) {
         if (warm || center == centers[0])
            ++*bad;
         rejected = center;
      } else if (reset) {
         if (center != centers[0] || warm != warm0)
            ++*bad;
      } else if (warm < 30000 || center == rejected || center == centers[0]) {
         ++*bad;
      }
      return;
   }
   if (!frame)
      warm0 = warm;
   printf("stage=pose frame=%u center=%08" PRIx32 " border=%08" PRIx32
          " warm=%u title=%u alpha_errors=%u\n",frame,center,border,warm,cream,alpha);
   if (samples >= SAMPLES || warm < 30000 || cream < 3000 || alpha) {
      ++*bad;
      return;
   }
   for (unsigned i = 0; i < samples; ++i) {
      int repeated = frame == FRAMES && i == 0;
      if (border != borders[i] || ((center == centers[i]) != repeated))
         ++*bad;
   }
   centers[samples] = center;
   borders[samples++] = border;
   if (frame == 0 && output[0] && !save_png(memory,stride))
      ++*bad;
}

static int
compare_ns(const void *a, const void *b)
{
   uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
   return (x > y) - (x < y);
}

/* Exercise the same clock as the app. This reader is more conservative than
 * the app because we wait for the producer fence before advancing the clock. */
static int
cadence(struct rose_scene *scene)
{
   enum { MOVING = 3*ROSE_HZ };
   struct rose_clock clock = {0};
   struct delivery_times times = {0};
   uint64_t ns[MOVING], cold[2];
   unsigned late = 0;
   for (unsigned j = 0; j < MOVING+2; ++j) {
      if (clock.next) {
         struct timespec t = {(time_t)(clock.next/1000000000),(long)(clock.next%1000000000)};
         int rc;
         do {
            rc = clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&t,NULL);
         } while (rc == EINTR);
         if (rc)
            return 0;
      }
      uint64_t start = now_ns(), due = clock.next;
      unsigned bad = 0;
      if (!rose_present(scene,rose_time(&clock,start)) ||
          !read_window(FRAMES+3+j,(j == 0 || j == MOVING+1) ? &bad : NULL,&times) ||
          bad || !rose_advance(&clock,start,times.ready) || times.ready <= start)
         return 0;
      if (j < 2)
         cold[j] = times.ready-start;
      else {
         ns[j-2] = times.ready-due;
         late += times.ready >= due + ROSE_STEP_NS;
      }
   }
   qsort(ns,MOVING,sizeof(*ns),compare_ns);
   printf("stage=cadence hz=%u moving=%u cold_ns=%" PRIu64 ",%" PRIu64
          " p50_ns=%" PRIu64 " p95_ns=%" PRIu64 " max_ns=%" PRIu64 " late=%u skipped=%u\n",
          ROSE_HZ,MOVING,cold[0],cold[1],ns[(MOVING-1)/2],ns[(95*MOVING+99)/100-1],
          ns[MOVING-1],late,clock.missed);
   return 1;
}

int
main(int argc, char **argv)
{
   char directory[PATH_MAX];
   int ok = 0;
   struct rose_scene *scene = NULL;
   const char *stage = "reader";
   uint64_t start, first = 0;
   setvbuf(stdout,NULL,_IONBF,0);
   if (argc == 2 && !strcmp(argv[1],"--sustain"))
      sustained = PERIODIC;
   if (argc == 2 && !strcmp(argv[1],"--endpoints"))
      sustained = ENDPOINTS;
   if ((!sustained && argc != 1 && (argc != 2 || strcmp(argv[1],"--capture"))) ||
       !realpath(argv[0],directory))
      return 2;
   char *slash = strrchr(directory,'/');
   if (!slash || slash == directory)
      return 2;
   *slash = 0;
   char library[PATH_MAX];
   if (!rose_native_directory(library,sizeof(library)) || strcmp(library,directory))
      return 2;
   if (argc == 2 && !sustained) {
      int n = snprintf(output,sizeof(output),"%s/frame.png",directory);
      if (n < 1 || n >= (int)sizeof(output))
         return 2;
   }
   if (!open_reader())
      goto done;
   start = now_ns();
   stage = "scene";
   scene = rose_open(window,directory);
   if (!scene || rose_width(scene) != WIDTH || rose_height(scene) != HEIGHT ||
       rose_triangles(scene) != 49200)
      goto done;
   printf("stage=scene renderer=zink (PowerVR Rogue GM9446) mesa=22.1.7 depth=%d triangles=%d\n",
          rose_depth(scene),rose_triangles(scene));
   if (sustained) {
      stage = "sustain";
      ok = sustain(scene);
      goto done;
   }
   for (unsigned i = 0; i <= FRAMES; ++i) {
      struct delivery_times times = {0};
      unsigned bad = 0;
      uint64_t begin = now_ns();
      float t = i == FRAMES ? 0.f : i/15.f;
      stage = "delivery";
      if (!rose_present(scene,t) || !read_window(i,i % 15 == 0 ? &bad : NULL,&times))
         goto done;
      stage = bad ? "pose" : "clock";
      if (bad || !begin || !start || times.ready <= begin || times.ready <= start)
         goto done;
      if (!i)
         first = (times.ready-start)/1000;
      else
         printf("stage=ready frame=%u ns=%" PRIu64 "\n",i,times.ready-begin);
   }
   printf("stage=delivery first_us=%" PRIu64 " buffers=%u sync_files=%u stride=%u\n",
          first,buffers,sync_files,row_stride);
   stage = "summary";
   if (samples != SAMPLES || buffers < 2)
      goto done;
   /* Probe real occlusion. Only the indexed petals enable depth testing. */
   stage = "depth_control";
   unsigned bad = 0;
   glDepthFunc(GL_NEVER);
   if (!rose_present(scene,0) || !read_window(FRAMES+1,&bad,NULL) || bad)
      goto done;
   glDepthFunc(GL_ALWAYS);
   if (!rose_present(scene,0) || !read_window(FRAMES+2,&bad,NULL) || bad)
      goto done;
   stage = "recreate";
   int depth = rose_depth(scene);
   int closed = rose_close(scene);
   scene = NULL;
   AImageReader_delete(reader);
   reader = NULL;
   window = NULL;
   buffers = sync_files = row_stride = 0;
   if (!closed || !open_reader())
      goto done;
   scene = rose_open(window,directory);
   if (!scene || rose_depth(scene) != depth || rose_width(scene) != WIDTH ||
       rose_height(scene) != HEIGHT)
      goto done;
   stage = "cadence";
   ok = cadence(scene);
done:
   if (!rose_close(scene))
      ok = 0;
   if (reader)
      AImageReader_delete(reader);
   if (!ok)
      fprintf(stderr,"stage=preview check=%s renderer_error=%s\n",stage,rose_error());
   puts(!ok ? "result=preview_failed" :
        sustained ? "result=gm9446_sustain_ok" : "result=gm9446_preview_ok");
   return ok ? 0 : 4;
}
