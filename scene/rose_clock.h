/* SPDX-License-Identifier: MIT */
#ifndef BLOODROSE_CLOCK_H
#define BLOODROSE_CLOCK_H

#include <stdint.h>

enum { ROSE_HZ = 30, ROSE_STEP_NS = 1000000000 / ROSE_HZ };

struct rose_clock {
   uint64_t next, origin;
   unsigned cold, missed;
};

static inline float
rose_time(const struct rose_clock *clock, uint64_t now)
{
   return clock->origin && now >= clock->origin ? (float)((now-clock->origin)*1e-9) : 0;
}

/* Two cold swaps show the same pose. Once moving, preserve the phase of the
 * target clock rather than adding rendering time to every frame interval. */
static inline int
rose_advance(struct rose_clock *clock, uint64_t start, uint64_t end)
{
   if (!start || end < start || start < clock->next)
      return 0;
   if (clock->cold < 2) {
      clock->next = end;
      if (++clock->cold == 2) {
         clock->origin = end;
         clock->next += ROSE_STEP_NS;
      }
   } else {
      if (!clock->next)
         clock->next = start; /* first presentation after resuming */
      uint64_t skipped = (end-clock->next) / ROSE_STEP_NS;
      clock->missed += (unsigned)skipped;
      clock->next += (skipped+1)*ROSE_STEP_NS;
   }
   return 1;
}
#endif
