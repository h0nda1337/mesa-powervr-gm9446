/* SPDX-License-Identifier: MIT
 * Consumer for a private, off-display Android BufferQueue. No camera or
 * screen capture is involved. The sole producer is the test's own EGL window.
 */
#ifndef ROSE_WINDOW_H
#define ROSE_WINDOW_H

#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <media/NdkImageReader.h>
#include <poll.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>

static AImageReader *reader;
static ANativeWindow *window;
static uint64_t buffer_ids[8];
static unsigned buffers, sync_files, row_stride;

#ifdef ROSE_HELD_IMAGES
/* Only the stock GLES small-pattern test uses this bounded reader history.
 * CPU locks and fences are released in the same iteration as before. */
enum { READER_LIMIT = ROSE_HELD_IMAGES + 1 };
static AImage *held_images[ROSE_HELD_IMAGES];
static void
release_held_images(void)
{
   for (unsigned i = 0; i < ROSE_HELD_IMAGES; ++i) {
      if (held_images[i])
         AImage_delete(held_images[i]);
      held_images[i] = NULL;
   }
}
#else
enum { READER_LIMIT = 3 };
#endif

struct delivery_times {
   uint64_t acquired, ready;
};

static inline uint64_t
now_ns(void)
{
   struct timespec t;
   if (clock_gettime(CLOCK_MONOTONIC, &t))
      return 0;
   return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static int
open_reader(void)
{
   media_status_t status =
      AImageReader_newWithUsage(WIDTH, HEIGHT, AIMAGE_FORMAT_RGBA_8888,
                                AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, READER_LIMIT, &reader);
   if (status != AMEDIA_OK || !reader) {
      fprintf(stderr, "stage=reader error=%d\n", status);
      return 0;
   }
   status = AImageReader_getWindow(reader, &window);
   if (status != AMEDIA_OK || !window || ANativeWindow_getWidth(window) != WIDTH ||
       ANativeWindow_getHeight(window) != HEIGHT) {
      fprintf(stderr, "stage=native_window error=%d\n", status);
      return 0;
   }
   printf("stage=reader format=RGBA8 size=%dx%d\n", WIDTH, HEIGHT);
   return 1;
}

/* acquireNextImageAsync returns the acquire fence to the caller. Wait for
 * the producer before a CPU read. A negative fd means it is already ready. */
static int
read_window(unsigned frame, unsigned *mismatch, struct delivery_times *times)
{
   AImage *image = NULL;
   AHardwareBuffer *buffer = NULL;
   AHardwareBuffer_Desc desc = {0};
   void *memory = NULL;
   int fence = -1, ok = 0;
   uint64_t id = 0;
   media_status_t status = AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
   for (int i = 0; i < 500 && status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE; ++i) {
      status = AImageReader_acquireNextImageAsync(reader, &image, &fence);
      if (status == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE)
         usleep(2000);
   }
   if (status != AMEDIA_OK || !image) {
      fprintf(stderr, "stage=acquire frame=%u error=%d\n", frame, status);
      goto done;
   }
   if (times)
      times->acquired = now_ns();
   if (fence >= 0) {
      struct pollfd event = { .fd = fence, .events = POLLIN };
      if (poll(&event, 1, 3000) != 1 || !(event.revents & POLLIN) ||
          (event.revents & (POLLERR | POLLNVAL))) {
         fprintf(stderr, "stage=fence frame=%u error=wait\n", frame);
         /* Transfer ownership of the unconsumed fence on this error path. */
         AImage_deleteAsync(image, fence);
         return 0;
      }
      ++sync_files;
   }
   if (times)
      times->ready = now_ns();
   if (AImage_getHardwareBuffer(image, &buffer) != AMEDIA_OK || !buffer ||
       AHardwareBuffer_getId(buffer, &id) != 0) {
      fprintf(stderr, "stage=hardware_buffer error=unavailable\n");
      goto done;
   }
   AHardwareBuffer_describe(buffer, &desc);
   if (desc.width != WIDTH || desc.height != HEIGHT || desc.stride < WIDTH ||
       desc.layers != 1 || desc.format != AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM ||
       !(desc.usage & AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT)) {
      fprintf(stderr, "stage=hardware_buffer format=%u size=%ux%u stride=%u gpu_color=%d\n",
              desc.format, desc.width, desc.height, desc.stride,
              !!(desc.usage & AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT));
      goto done;
   }
   if (row_stride && row_stride != desc.stride)
      goto done;
   row_stride = desc.stride;
   unsigned slot = 0;
   while (slot < buffers && buffer_ids[slot] != id)
      ++slot;
   if (slot == buffers) {
      if (buffers >= sizeof(buffer_ids) / sizeof(buffer_ids[0]))
         goto done;
      buffer_ids[buffers++] = id;
   }
   /* A timed run can skip CPU access between its reference frames. */
   if (!mismatch) {
      ok = 1;
      goto done;
   }
   int rc = AHardwareBuffer_lock(buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, NULL, &memory);
   if (rc != 0) {
      fprintf(stderr, "stage=lock error=%d\n", rc);
      goto done;
   }
   if (memory) {
      check_pixels(memory, desc.stride, frame, mismatch);
      ok = 1;
   }
   if (AHardwareBuffer_unlock(buffer, NULL) != 0)
      ok = 0;
done:
   if (fence >= 0)
      close(fence);
   /* The hardware buffer is borrowed from this image. */
#ifdef ROSE_HELD_IMAGES
   if (ok && image) {
      unsigned index = frame % ROSE_HELD_IMAGES;
      if (held_images[index])
         AImage_delete(held_images[index]);
      held_images[index] = image;
      image = NULL;
   }
#endif
   if (image)
      AImage_delete(image);
   return ok;
}

#endif
