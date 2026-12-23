/* SPDX-License-Identifier: MIT
 * Optional long run for rose-preview. The app libraries are unchanged.
 * Record in memory and write to stdout only after the last fence.
 */
#ifndef BLOODROSE_SUSTAIN_H
#define BLOODROSE_SUSTAIN_H

#include <sys/resource.h>

enum { SUSTAIN_MOVING = 45 * ROSE_HZ, SUSTAIN_STRIDE = 3 * ROSE_HZ };
enum { PERIODIC = 1, ENDPOINTS = 2 };
static int sustained;
static struct checkpoint {
   uint32_t center, border;
   long peak_kib;
} points[2 + SUSTAIN_MOVING / SUSTAIN_STRIDE];

static void
check_checkpoint(const void *memory, unsigned stride, unsigned frame, unsigned *bad)
{
   unsigned i = frame < 2 ? frame : 1 + (frame-1) / SUSTAIN_STRIDE;
   if (i >= sizeof(points)/sizeof(*points) || (frame >= 2 && (frame-1) % SUSTAIN_STRIDE)) {
      ++*bad;
      return;
   }
   struct checkpoint *p = &points[i];
   for (unsigned y = 0; y < HEIGHT; ++y) {
      const uint8_t *row = (const uint8_t *)memory + (size_t)y*stride*4;
      if (y >= 900 && y < 1500)
         p->center = crc32(p->center,row+240*4,600*4);
      if (y < 600 || y >= 1800)
         p->border = crc32(p->border,row,WIDTH*4);
   }
   struct rusage stats = {0};
   if (getrusage(RUSAGE_SELF,&stats) || stats.ru_maxrss <= 0)
      ++*bad;
   p->peak_kib = stats.ru_maxrss;
   unsigned prev = sustained == ENDPOINTS && i > 1 ? 1 : i ? i-1 : 0;
   if (p->border != points[0].border ||
       (i && (p->center == points[prev].center) != (i == 1)))
      ++*bad;
}

static int
sustain(struct rose_scene *scene)
{
   static struct interval {
      uint64_t wake, swap, acquire, ready;
   } rows[SUSTAIN_MOVING+2];
   struct rose_clock clock = {0};
   for (unsigned i = 0; i < SUSTAIN_MOVING+2; ++i) {
      if (clock.next) {
         struct timespec at = {(time_t)(clock.next/1000000000),(long)(clock.next%1000000000)};
         int rc;
         do {
            rc = clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&at,NULL);
         } while (rc == EINTR);
         if (rc)
            return 0;
      }
      uint64_t start = now_ns();
      /* The first two stationary draws have no latency budget. */
      uint64_t due = i < 2 ? start : clock.next;
      if (!start || start < due || !rose_present(scene,rose_time(&clock,start)))
         return 0;
      uint64_t swap = now_ns();
      struct delivery_times t = {0};
      unsigned bad = 0;
      int sample = i < 2 || i == SUSTAIN_MOVING+1 ||
                   (sustained == PERIODIC && !((i-1) % SUSTAIN_STRIDE));
      if (!read_window(i,sample ? &bad : NULL,&t) || bad ||
          swap < start || t.acquired < swap || t.ready < t.acquired ||
          !rose_advance(&clock,start,t.ready))
         return 0;
      rows[i] = (struct interval){start-due,swap-due,t.acquired-due,t.ready-due};
   }
   for (unsigned i = 0; i < SUSTAIN_MOVING+2; ++i) {
      struct interval r = rows[i];
      printf("stage=interval index=%u ns=%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
             i,r.wake,r.swap,r.acquire,r.ready);
   }
   for (unsigned i = 0; i < sizeof(points)/sizeof(*points); ++i) {
      if (sustained == ENDPOINTS && i > 1 && i < sizeof(points)/sizeof(*points)-1)
         continue;
      struct checkpoint p = points[i];
      printf("stage=checkpoint index=%u center=%08" PRIx32 " border=%08" PRIx32 " peak_kib=%ld\n",
             i < 2 ? i : 1+(i-1)*SUSTAIN_STRIDE,p.center,p.border,p.peak_kib);
   }
   printf("stage=sustain moving=%d hz=%d skipped=%u buffers=%u sync_files=%u stride=%u\n",
          SUSTAIN_MOVING,ROSE_HZ,clock.missed,buffers,sync_files,row_stride);
   return buffers >= 2;
}
#endif
