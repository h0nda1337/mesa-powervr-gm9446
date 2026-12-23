/* SPDX-License-Identifier: MIT
 *
 * A compiler input only. There is no Vulkan pipeline or queue submission here.
 * Input 0..1 is a normalized xy pair with the origin at the top left.
 * Output 0..3 is clip position. Output 4 is a packed RGBA8 tint.
 * No _common suffix: USCgen must emit an actual per-target program.
 */
#include "pco/usclib/libcl.h"
#include "compiler/libcl/libcl_vk.h"

KERNEL(1)
vs_bloodrose(void)
{
   float2 xy = as_float2(nir_load_vtxin_pco(2, 0));
   float2 clip = xy * (float2)(2.0f, -2.0f) + (float2)(-1.0f, 1.0f);
   nir_uvsw_write_pco(0, (float4)(clip, 0.0f, 1.0f));
   nir_uvsw_write_pco(4, 0xff3978e9U); /* #E97839 with full alpha */
}
