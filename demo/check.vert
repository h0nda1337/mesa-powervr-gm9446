#version 450
// SPDX-License-Identifier: MIT
// A single oversized triangle, no vertex input and no diagonal seam.
void main()
{
    const vec2 v[3] = vec2[3](vec2(-1, -1), vec2(3, -1), vec2(-1, 3));
    gl_Position = vec4(v[gl_VertexIndex], 0, 1);
}
