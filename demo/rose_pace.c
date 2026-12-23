/* SPDX-License-Identifier: MIT
 * Serial producer-to-ready latency, not panel FPS or a GPU timestamp.
 * Both builds use the same pixels, shader, reader and acquisition fences.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "rose_shader.h"

enum { WIDTH = 1080, HEIGHT = 2400, WARM = 8, SAMPLES = 60, COUNT = WARM + SAMPLES };
typedef uint8_t pixel[4];
static pixel source[2][HEIGHT][WIDTH];

/* Original, deterministic textures. This cost is outside all timings. */
static void
prepare_pixels(void)
{
   static const pixel palette[] = {
      {3,1,0,255}, {21,9,3,255}, {41,17,7,255}, {55,21,9,255},
      {70,26,11,255}, {85,32,13,255}, {96,37,16,255}, {102,39,18,255},
      {128,50,25,255}, {233,120,57,255}, {242,230,223,255}, {195,170,160,255}
   };
   for (int y = 0; y < HEIGHT; ++y) {
      int dy = y - HEIGHT / 2;
      for (int x = 0; x < WIDTH; ++x) {
         int dx = x - WIDTH / 2;
         unsigned ring = (dx * dx + dy * dy) / 24001;
         for (unsigned k = 0; k < 2; ++k)
            memcpy(source[k][y][x], palette[(ring + 5 * k) % 12], 4);
      }
   }
}

static unsigned
shift(unsigned frame)
{
   return (frame * 11u) % WIDTH;
}

static void
check_pixels(const void *memory, unsigned stride, unsigned frame, unsigned *mismatch)
{
   /* Production coordinates start at the bottom left. Check both halves
    * of the wrapped row, ignoring the padding supplied by the gralloc. */
   unsigned cut = shift(frame);
   for (unsigned y = 0; y < HEIGHT; ++y) {
      const pixel *got = (const pixel *)memory + (size_t)y * stride;
      const pixel *want = source[frame & 1][HEIGHT - y - 1];
      if (memcmp(got, want + cut, sizeof(pixel) * (WIDTH - cut)) ||
          (cut && memcmp(got + WIDTH - cut, want, sizeof(pixel) * cut))) {
         for (unsigned x = 0; x < WIDTH; ++x)
            *mismatch += memcmp(got[x], want[(x + cut) % WIDTH], 4) != 0;
      }
   }
}

#include "rose_window.h"

struct sample {
   uint64_t start, updated, swapped;
   struct delivery_times delivery;
   uint64_t released;
};

static struct sample trace[2][COUNT];

static const char *
mode(int upload)
{
   return upload ? "upload" : "resident";
}

static int
checkpoint(unsigned frame)
{
   return frame < 2 || frame + 1 == COUNT;
}

static int
phase(EGLDisplay display, EGLSurface surface, GLuint *textures, GLint offset, int upload)
{
   for (unsigned i = 0; i < COUNT; ++i) {
      struct sample *s = &trace[upload][i];
      unsigned errors = 0;
      s->start = now_ns();
      glBindTexture(GL_TEXTURE_2D, textures[upload ? 2 : i & 1]);
      if (upload)
         glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE,
                         source[i & 1]);
      s->updated = now_ns();
      glUniform1f(offset, shift(i));
      glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      if (!eglSwapBuffers(display, surface)) {
         fprintf(stderr, "stage=swap frame=%u egl_error=0x%x\n", i, eglGetError());
         return 0;
      }
      s->swapped = now_ns();
      if (!read_window(i, checkpoint(i) ? &errors : NULL, &s->delivery)) {
         fprintf(stderr, "stage=delivery mode=%s frame=%u buffers=%u stride=%u\n",
                 mode(upload), i, buffers, row_stride);
         return 0;
      }
      s->released = now_ns();
      GLenum err = glGetError();
      if (err || errors) {
         fprintf(stderr, "stage=verify mode=%s frame=%u gl_error=0x%x mismatches=%u\n",
                 mode(upload), i, err, errors);
         return 0;
      }
      if (!s->start || s->start > s->updated || s->updated > s->swapped ||
          s->swapped > s->delivery.acquired || s->delivery.acquired > s->delivery.ready ||
          s->delivery.ready > s->released || s->start == s->delivery.ready) {
         fprintf(stderr, "stage=clock frame=%u error=nonmonotonic\n", i);
         return 0;
      }
   }
   return 1;
}

/* No console I/O in the measured sequence. */
static void
report(int upload)
{
   for (unsigned i = 0; i < COUNT; ++i) {
      const struct sample *s = &trace[upload][i];
      printf("sample=%s,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
             ",%" PRIu64 ",%u\n", mode(upload), i, s->updated - s->start,
             s->swapped - s->updated, s->delivery.acquired - s->swapped,
             s->delivery.ready - s->delivery.acquired, s->released - s->delivery.ready,
             checkpoint(i) ? WIDTH * HEIGHT : 0);
   }
}

static int
exercise(EGLDisplay display, EGLSurface surface, int first, uint64_t init_start)
{
   static const GLfloat triangle[] = { -1, -1, 3, -1, -1, 3 };
   GLuint v = shader(GL_VERTEX_SHADER,
      "#version 100\n"
      "attribute vec2 pos;\n"
      "void main(){gl_Position=vec4(pos,0.0,1.0);}\n");
   GLuint f = shader(GL_FRAGMENT_SHADER,
      "#version 100\n"
      "precision highp float;\n"
      "uniform sampler2D scene;\n"
      "uniform float offset;\n"
      "void main(){\n"
      "  vec2 p=gl_FragCoord.xy+vec2(offset,0.0);\n"
      "  if (p.x>=1080.0) p.x-=1080.0;\n"
      "  gl_FragColor=texture2D(scene,p/vec2(1080.0,2400.0));\n"
      "}\n");
   GLuint program = glCreateProgram(), vertices = 0, textures[3] = {0};
   int ok = 0;
   if (!v || !f || !program) {
      fprintf(stderr, "stage=program error=unavailable\n");
      goto done;
   }
   glAttachShader(program, v);
   glAttachShader(program, f);
   glBindAttribLocation(program, 0, "pos");
   glLinkProgram(program);
   GLint linked = 0;
   glGetProgramiv(program, GL_LINK_STATUS, &linked);
   if (!linked) {
      char log[512] = {0};
      glGetProgramInfoLog(program, sizeof(log), NULL, log);
      fprintf(stderr, "stage=link error=%s\n", log);
      goto done;
   }
   glUseProgram(program);
   GLint scene = glGetUniformLocation(program, "scene");
   GLint offset = glGetUniformLocation(program, "offset");
   if (scene < 0 || offset < 0) {
      fprintf(stderr, "stage=uniform error=missing\n");
      goto done;
   }
   glUniform1i(scene, 0);
   glGenBuffers(1, &vertices);
   glBindBuffer(GL_ARRAY_BUFFER, vertices);
   glBufferData(GL_ARRAY_BUFFER, sizeof(triangle), triangle, GL_STATIC_DRAW);
   glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
   glEnableVertexAttribArray(0);
   glViewport(0, 0, WIDTH, HEIGHT);
   glDisable(GL_DITHER);
   glDisable(GL_BLEND);
   glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
   glActiveTexture(GL_TEXTURE0);
   glGenTextures(3, textures);
   for (unsigned i = 0; i < 3; ++i) {
      glBindTexture(GL_TEXTURE_2D, textures[i]);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, WIDTH, HEIGHT, 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, i < 2 ? source[i] : NULL);
   }
   /* Finish initialization once. Each subsequent delivery uses the reader's
    * acquire fence instead. Neither phase calls glReadPixels or glFinish. */
   glFinish();
   GLenum error = glGetError();
   if (error) {
      fprintf(stderr, "stage=setup gl_error=0x%x\n", error);
      goto done;
   }
   if (!phase(display, surface, textures, offset, first) ||
       !phase(display, surface, textures, offset, 1 - first))
      goto done;
   /* The reader releases each frame before the next draw. Stock GLES can
    * reuse the very same backing store. Zink's swapchain rotates images. */
#ifdef ROSE_SYSTEM_GLES
   const unsigned min_buffers = 1;
#else
   const unsigned min_buffers = 2;
#endif
   if (!init_start || trace[first][0].start <= init_start || buffers < min_buffers) {
      fprintf(stderr, "stage=sequence clock_ok=%d buffers=%u sync_files=%u stride=%u\n",
              !!init_start && trace[first][0].start > init_start, buffers, sync_files, row_stride);
      goto done;
   }
   printf("stage=timing first=%s warm=%d samples=%d init_ns=%" PRIu64 "\n",
          mode(first), WARM, SAMPLES, trace[first][0].start - init_start);
   report(first);
   report(1 - first);
   printf("stage=queue buffers=%u sync_files=%u stride=%u\n", buffers, sync_files, row_stride);
   ok = 1;
done:
   glDisableVertexAttribArray(0);
   glDeleteBuffers(1, &vertices);
   glDeleteTextures(3, textures);
   glUseProgram(0);
   if (program) glDeleteProgram(program);
   if (v) glDeleteShader(v);
   if (f) glDeleteShader(f);
   return ok && glGetError() == GL_NO_ERROR;
}

int
main(int argc, char **argv)
{
   if (argc > 2 || (argc == 2 && strcmp(argv[1], "--upload-first") != 0))
      return 2;
   setvbuf(stdout, NULL, _IONBF, 0);
#ifndef ROSE_SYSTEM_GLES
   char dir[PATH_MAX];
   if (!realpath(argv[0], dir))
      return 2;
   char *slash = strrchr(dir, '/');
   if (!slash || slash == dir)
      return 2;
   *slash = '\0';
   if (setenv("LIBGL_DRIVERS_PATH", dir, 1) ||
       setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1) ||
       setenv("GALLIUM_THREAD", "0", 1))
      return 2;
   const char *target = "zink (PowerVR Rogue GM9446)";
   const char *driver = "zink";
#else
   const char *target = "PowerVR Rogue GM9446";
   const char *driver = "stock";
#endif
   prepare_pixels();
   uint64_t init_start = now_ns();
#ifdef ROSE_SYSTEM_GLES
   EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
#else
   EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_ANDROID_KHR, NULL, NULL);
#endif
   EGLContext ctx = EGL_NO_CONTEXT;
   EGLSurface surface = EGL_NO_SURFACE;
   EGLConfig configs[64], config = NULL;
   EGLint count = 0;
   int ok = 0;
   const EGLint attrs[] = {
      EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
      EGL_NONE
   };
   const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
   if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, NULL, NULL))
      return 3;
   if (!eglBindAPI(EGL_OPENGL_ES_API) ||
       !eglChooseConfig(dpy, attrs, configs, 64, &count))
      goto done;
   for (EGLint i = 0; i < count; ++i) {
      EGLint format = 0, samples = 0;
      if (eglGetConfigAttrib(dpy, configs[i], EGL_NATIVE_VISUAL_ID, &format) &&
          eglGetConfigAttrib(dpy, configs[i], EGL_SAMPLES, &samples) &&
          format == WINDOW_FORMAT_RGBA_8888 && !samples) {
         config = configs[i];
         break;
      }
   }
   if (!config || !open_reader())
      goto done;
   surface = eglCreateWindowSurface(dpy, config, window, NULL);
   ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, context);
   if (surface == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT ||
       !eglMakeCurrent(dpy, surface, surface, ctx) || !eglSwapInterval(dpy, 1))
      goto done;
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   if (!renderer || !version || strcmp(renderer, target) || !strstr(version, "OpenGL ES")) {
      fprintf(stderr, "stage=context renderer=%s version=%s\n",
              renderer ? renderer : "(null)", version ? version : "(null)");
      goto done;
   }
#ifndef ROSE_SYSTEM_GLES
   if (!strstr(version, "Mesa 22.1.7"))
      goto done;
#endif
   printf("stage=pace driver=%s renderer=%s\n", driver, renderer);
   ok = exercise(dpy, surface, argc == 2, init_start);
done:
   if (!ok)
      fprintf(stderr, "stage=cleanup egl_error=0x%x\n", eglGetError());
   if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT))
      ok = 0;
   if (ctx != EGL_NO_CONTEXT && !eglDestroyContext(dpy, ctx))
      ok = 0;
   if (surface != EGL_NO_SURFACE && !eglDestroySurface(dpy, surface))
      ok = 0;
   if (!eglTerminate(dpy) || !eglReleaseThread())
      ok = 0;
   if (reader)
      AImageReader_delete(reader);
   puts(ok ? "result=gm9446_pace_ok" : "result=pace_failed");
   return ok ? 0 : 4;
}
