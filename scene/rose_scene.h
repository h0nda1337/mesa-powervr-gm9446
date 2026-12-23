/* SPDX-License-Identifier: MIT */
#ifndef BLOODROSE_SCENE_H
#define BLOODROSE_SCENE_H

#include <android/native_window.h>
#include <stddef.h>

struct rose_scene;

int rose_native_directory(char *directory, size_t capacity);
struct rose_scene *rose_open(ANativeWindow *window, const char *directory);
int rose_present(struct rose_scene *s, float seconds);
int rose_close(struct rose_scene *s);
int rose_triangles(const struct rose_scene *s);
int rose_depth(const struct rose_scene *s);
int rose_width(const struct rose_scene *s);
int rose_height(const struct rose_scene *s);
const char *rose_error(void);

#endif
