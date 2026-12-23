/* SPDX-License-Identifier: MIT
 * CPU reference shared by the independent Vulkan, Zink and stock GLES paths.
 * The API consumer always hands us the top row first. Ignore row padding.
 */
#ifndef ROSE_CHECK_IMAGE_H
#define ROSE_CHECK_IMAGE_H
#include <stdint.h>
#include <string.h>
#include <zlib.h>
enum { W = 256, H = 256, DRAWS = 16 };
struct check_result { unsigned covered, errors, mirrored; uint32_t crc; };

static struct check_result
compare_image(const void *memory, unsigned stride, unsigned frame)
{
   const uint8_t (*rgba)[4] = memory;
   uint32_t crc = 0;
   const uint8_t colors[][4] = {
      {0x46,0x1a,0x0b,255}, {0x80,0x32,0x19,255}, {0xe9,0x78,0x39,255},
      {0xf2,0xe6,0xdf,255}, {3,1,0,255},
   };
   unsigned covered = 0, errors = 0, mirror_errors = 0;
   unsigned top = (frame*3)&15;
   for (unsigned y = 0; y < H; ++y) {
      crc = crc32(crc,rgba[y*stride],W*4);
      for (unsigned x = 0; x < W; ++x) {
         unsigned expected = 4;
         if (frame != DRAWS && x >= frame && x < W-frame && y >= top && y < H-top) {
            unsigned col = (x+5*frame)/32;
            unsigned row = (y+3*frame)/16;
            expected = (col ^ row ^ frame) % 4;
            ++covered;
         }
         if (memcmp(rgba[y*stride+x],colors[expected],4))
            ++errors;
         if (memcmp(rgba[y*stride+W-1-x],colors[expected],4))
            ++mirror_errors;
      }
   }
   return (struct check_result){covered,errors,mirror_errors,crc};
}
#endif
