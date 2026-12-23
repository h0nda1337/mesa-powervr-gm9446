#version 450
// SPDX-License-Identifier: MIT
layout(push_constant) uniform Phase { uint index; } phase;
layout(location = 0) out vec4 pixel;
void main()
{
    const vec3 palette[4] = vec3[4](vec3(70, 26, 11), vec3(128, 50, 25),
                                    vec3(233, 120, 57), vec3(242, 230, 223));
    uvec2 position = uvec2(gl_FragCoord.xy) + uvec2(5, 3) * phase.index;
    uint cell = (position.x >> 5) ^ (position.y >> 4) ^ phase.index;
    pixel = vec4(palette[cell & 3u] / 255.0, 1.0);
}
