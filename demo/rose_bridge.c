/* SPDX-License-Identifier: MIT
 * Build twice. Mesa/Zink produces an Android hardware buffer. A separate
 * system GLES process imports it and draws a mirrored version with an overlay.
 * Only the second, independent output buffer is locked by the CPU.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <media/NdkImageReader.h>
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include "rose_shader.h"

enum { WIDTH = 1080, HEIGHT = 2400, FRAMES = 16 };
static int channel = -1;
static unsigned edge_x(unsigned frame) { return 210 + 34 * frame; }
static unsigned edge_y(unsigned frame) { return 700 + 49 * frame; }

static int
same_shape(AHardwareBuffer *buffer, uint64_t *id)
{
   AHardwareBuffer_Desc desc = {0};
   uint64_t need = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                   AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT;
   AHardwareBuffer_describe(buffer, &desc);
   return desc.width == WIDTH && desc.height == HEIGHT && desc.layers == 1 &&
          desc.format == AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM && desc.stride >= WIDTH &&
          (desc.usage & need) == need && !AHardwareBuffer_getId(buffer, id);
}

#ifndef ROSE_CONSUMER

static AImageReader *reader;
static ANativeWindow *window;
static pid_t child;
static uint64_t seen[FRAMES];
static unsigned distinct, fences;

/* Start the control before setting Mesa options or creating an EGL context.
 * The socket pair is local, unnamed, and used only by these two processes. */
static int
start_pair(const char *path)
{
   char program[PATH_MAX], fd[24];
   int sockets[2];
   if (snprintf(program, sizeof(program), "%s/rose-consumer", path) >= (int)sizeof(program) ||
       socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sockets) != 0)
      return 0;
   snprintf(fd, sizeof(fd), "%d", sockets[1]);
   char *args[] = {program, fd, NULL};
   char *environment[] = {"PATH=/system/bin", "ANDROID_ROOT=/system", "ANDROID_DATA=/data", NULL};
   posix_spawn_file_actions_t actions;
   int error = posix_spawn_file_actions_init(&actions);
   if (!error) {
      error = posix_spawn_file_actions_addclose(&actions, sockets[0]);
      if (!error)
         error = posix_spawn(&child, program, &actions, NULL, args, environment);
      posix_spawn_file_actions_destroy(&actions);
   }
   close(sockets[1]);
   if (error) {
      close(sockets[0]);
      fprintf(stderr, "bridge=spawn error=%d\n", error);
      return 0;
   }
   channel = sockets[0];
   return 1;
}

static int
open_reader(void)
{
   media_status_t status =
      AImageReader_newWithUsage(WIDTH, HEIGHT, AIMAGE_FORMAT_RGBA_8888,
                                AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, 3, &reader);
   if (status != AMEDIA_OK || !reader ||
       AImageReader_getWindow(reader, &window) != AMEDIA_OK || !window)
      return 0;
   printf("stage=source size=%dx%d usage=gpu_sampled\n", WIDTH, HEIGHT);
   return 1;
}

static int
handoff(unsigned frame)
{
   AImage *image = NULL;
   AHardwareBuffer *buffer = NULL;
   int fence = -1, ok = 0;
   media_status_t rc = AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE;
   for (int i = 0; i < 500 && rc == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE; ++i) {
      rc = AImageReader_acquireNextImageAsync(reader, &image, &fence);
      if (rc == AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE)
         usleep(2000);
   }
   if (rc != AMEDIA_OK || !image)
      goto done;
   if (fence >= 0) {
      struct pollfd event = { .fd = fence, .events = POLLIN };
      if (poll(&event, 1, 3000) != 1 || !(event.revents & POLLIN) ||
          (event.revents & (POLLERR | POLLNVAL))) {
         AImage_deleteAsync(image, fence);
         return 0;
      }
      ++fences;
   }
   /* Keep the AImage until the receiver has consumed this frame. */
   uint64_t info[2] = {frame, 0};
   if (AImage_getHardwareBuffer(image, &buffer) != AMEDIA_OK || !buffer ||
       !same_shape(buffer, info + 1))
      goto done;
   unsigned j = 0;
   while (j < distinct && seen[j] != info[1])
      ++j;
   if (j == distinct)
      seen[distinct++] = info[1];
   uint8_t ack = 0;
   if (send(channel, info, sizeof(info), MSG_NOSIGNAL) != sizeof(info) ||
       AHardwareBuffer_sendHandleToUnixSocket(buffer, channel) != 0 ||
       recv(channel, &ack, 1, 0) != 1 || ack != frame + 1)
      goto done;
   ok = 1;
done:
   if (fence >= 0)
      close(fence);
   if (image)
      AImage_delete(image);
   return ok;
}

static const char fs[] =
   "#version 100\nprecision highp float;\nuniform vec2 edge;\n"
   "void main(){\n"
   "  vec2 p=gl_FragCoord.xy;\n"
   "  vec3 low=p.x<edge.x ? vec3(3,1,0) : vec3(128,50,25);\n"
   "  vec3 high=p.x<edge.x ? vec3(233,120,57) : vec3(242,230,223);\n"
   "  gl_FragColor=vec4((p.y<edge.y ? low : high)/255.0,1.0);\n"
   "}\n";

static int
draw(EGLDisplay display, EGLSurface surface, GLuint program)
{
   GLint edge = glGetUniformLocation(program, "edge");
   if (edge < 0)
      return 0;
   for (unsigned i = 0; i < FRAMES; ++i) {
      glUniform2f(edge, edge_x(i), edge_y(i));
      glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      if (glGetError() || !eglSwapBuffers(display, surface) || !handoff(i)) {
         fprintf(stderr, "bridge=source_failed frame=%u\n", i);
         return 0;
      }
   }
   return distinct >= 2 && distinct < FRAMES;
}

#else

/* Verify the reflected input, the vertical convention and a second-layer
 * rectangle. Android row zero is at the top. Ignore the gralloc padding. */
static void
check_pixels(const void *memory, unsigned stride, unsigned frame, unsigned *mismatch)
{
   static const uint8_t colors[5][4] = {
      {3,1,0,255}, {128,50,25,255}, {233,120,57,255}, {242,230,223,255},
      {102,39,18,255}
   };
   for (unsigned y = 0; y < HEIGHT; ++y) {
      const uint8_t *row = (const uint8_t *)memory + (size_t)y * stride * 4;
      unsigned gy = HEIGHT - 1 - y;
      for (unsigned x = 0; x < WIDTH; ++x) {
         unsigned k = (WIDTH - 1 - x >= edge_x(frame)) + 2 * (gy >= edge_y(frame));
         if (x >= 24 && x < 152 && gy >= 120 && gy < 184)
            k = 4;
         if (memcmp(row + 4 * x, colors[k], 4))
            ++*mismatch;
      }
   }
}

#include "rose_window.h"

static const char fs[] =
   "#version 100\nprecision highp float;\nuniform sampler2D layer;\n"
   "void main(){\n"
   "  vec2 uv=gl_FragCoord.xy/vec2(1080.0,2400.0);\n"
   "  gl_FragColor=texture2D(layer,vec2(1.0)-uv);\n"
   "}\n";

static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client_buffer;
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC bind_image;

static int
has_ext(const char *list, const char *token)
{
   if (!list)
      return 0;
   const size_t len = strlen(token);
   for (const char *p = list; (p = strstr(p, token)); p += len) {
      if ((p == list || p[-1] == ' ') && (!p[len] || p[len] == ' '))
         return 1;
   }
   return 0;
}

static int
consume(EGLDisplay display, EGLSurface surface, unsigned frame)
{
   uint64_t info[2], id = 0;
   AHardwareBuffer *input = NULL;
   EGLImageKHR image = EGL_NO_IMAGE_KHR;
   GLuint texture = 0;
   int ok = 0;
   unsigned mismatch = 0;
   const char *stage = "receive";
   if (recv(channel, info, sizeof(info), 0) != sizeof(info) || info[0] != frame ||
       AHardwareBuffer_recvHandleFromUnixSocket(channel, &input) != 0 || !input)
      goto done;
   stage = "metadata";
   if (!same_shape(input, &id) || id != info[1])
      goto done;
   stage = "client_buffer";
   EGLClientBuffer buffer = client_buffer(input);
   if (!buffer)
      goto done;
   const EGLint attr[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
   stage = "create_image";
   image = create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, buffer, attr);
   if (image == EGL_NO_IMAGE_KHR)
      goto done;
   stage = "bind_texture";
   glGenTextures(1, &texture);
   glBindTexture(GL_TEXTURE_2D, texture);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   bind_image(GL_TEXTURE_2D, (GLeglImageOES)image);
   if (glGetError())
      goto done;
   stage = "compose";
   glDrawArrays(GL_TRIANGLES, 0, 3);
   glEnable(GL_SCISSOR_TEST);
   glScissor(24, 120, 128, 64);
   glClearColor(102.0f/255.0f, 39.0f/255.0f, 18.0f/255.0f, 1.0f);
   glClear(GL_COLOR_BUFFER_BIT);
   glDisable(GL_SCISSOR_TEST);
   /* Do not release a borrowed producer frame while it is still sampled. */
   glFinish();
   if (glGetError() || !eglSwapBuffers(display, surface))
      goto done;
   stage = "readback";
   if (!read_window(frame, &mismatch, NULL) || mismatch)
      goto done;
   ok = 1;
done:
   if (!ok)
      fprintf(stderr, "bridge=%s frame=%u mismatches=%u egl_error=0x%x\n",
              stage, frame, mismatch, eglGetError());
   if (texture)
      glDeleteTextures(1, &texture);
   if (image != EGL_NO_IMAGE_KHR && !destroy_image(display, image))
      ok = 0;
   if (input)
      AHardwareBuffer_release(input);
   return ok && glGetError() == GL_NO_ERROR;
}

static int
draw(EGLDisplay display, EGLSurface surface, GLuint program)
{
   const char *exts = eglQueryString(display, EGL_EXTENSIONS);
   if (!has_ext(exts, "EGL_ANDROID_get_native_client_buffer") ||
       !has_ext(exts, "EGL_ANDROID_image_native_buffer") ||
       !has_ext(exts, "EGL_KHR_image_base") ||
       !has_ext((const char *)glGetString(GL_EXTENSIONS), "GL_OES_EGL_image")) {
      fprintf(stderr, "bridge=extensions unavailable\n");
      return 0;
   }
   client_buffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
   create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
   destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
   bind_image = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
   GLint layer = glGetUniformLocation(program, "layer");
   if (!client_buffer || !create_image || !destroy_image || !bind_image || layer < 0)
      return 0;
   glUniform1i(layer, 0);
   glActiveTexture(GL_TEXTURE0);
   for (unsigned frame = 0; frame < FRAMES; ++frame) {
      if (!consume(display, surface, frame))
         return 0;
      printf("stage=composite frame=%u shared_id_match=1 pixels=%u mismatches=0\n",
             frame, WIDTH * HEIGHT);
      uint8_t ack = frame + 1;
      if (send(channel, &ack, 1, MSG_NOSIGNAL) != 1)
         return 0;
   }
   printf("stage=sink buffers=%u sync_files=%u stride=%u\n", buffers, sync_files, row_stride);
   return 1;
}
#endif

static int
exercise(EGLDisplay display, EGLSurface surface)
{
   static const GLfloat tri[] = {-1,-1, 3,-1, -1,3};
   GLuint v = shader(GL_VERTEX_SHADER,
                     "#version 100\nattribute vec2 p;\nvoid main(){gl_Position=vec4(p,0.,1.);}\n");
   GLuint f = shader(GL_FRAGMENT_SHADER, fs);
   GLuint program = glCreateProgram(), vertices = 0;
   int ok = 0;
   if (!v || !f || !program)
      goto done;
   glAttachShader(program, v);
   glAttachShader(program, f);
   glBindAttribLocation(program, 0, "p");
   glLinkProgram(program);
   GLint linked = 0;
   glGetProgramiv(program, GL_LINK_STATUS, &linked);
   if (!linked)
      goto done;
   glUseProgram(program);
   glGenBuffers(1, &vertices);
   glBindBuffer(GL_ARRAY_BUFFER, vertices);
   glBufferData(GL_ARRAY_BUFFER, sizeof(tri), tri, GL_STATIC_DRAW);
   glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
   glEnableVertexAttribArray(0);
   glViewport(0, 0, WIDTH, HEIGHT);
   glDisable(GL_DITHER);
   glDisable(GL_BLEND);
   glClearColor(0, 1, 0, 1);
   ok = draw(display, surface, program);
done:
   glDisableVertexAttribArray(0);
   glDeleteBuffers(1, &vertices);
   glUseProgram(0);
   if (program) glDeleteProgram(program);
   if (v) glDeleteShader(v);
   if (f) glDeleteShader(f);
   return ok && glGetError() == GL_NO_ERROR;
}

static int
session(void)
{
#ifdef ROSE_CONSUMER
   EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
   const char *target = "PowerVR Rogue GM9446";
   const char *role = "consumer";
#else
   EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_ANDROID_KHR, NULL, NULL);
   const char *target = "zink (PowerVR Rogue GM9446)";
   const char *role = "producer";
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
      return 0;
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
       !eglMakeCurrent(dpy, surface, surface, ctx))
      goto done;
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   if (!renderer || !version || strcmp(renderer, target) || !strstr(version, "OpenGL ES"))
      goto done;
#ifndef ROSE_CONSUMER
   if (!strstr(version, "Mesa 22.1.7"))
      goto done;
#endif
   printf("stage=%s renderer=%s\n", role, renderer);
   ok = exercise(dpy, surface);
done:
   if (!ok)
      fprintf(stderr, "bridge=%s_failed egl_error=0x%x\n", role, eglGetError());
   if (!eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT))
      ok = 0;
   if (ctx != EGL_NO_CONTEXT && !eglDestroyContext(dpy, ctx))
      ok = 0;
   if (surface != EGL_NO_SURFACE && !eglDestroySurface(dpy, surface))
      ok = 0;
   if (!eglTerminate(dpy))
      ok = 0;
   if (!eglReleaseThread())
      ok = 0;
   if (reader)
      AImageReader_delete(reader);
   return ok;
}

int
main(int argc, char **argv)
{
   setvbuf(stdout, NULL, _IONBF, 0);
   signal(SIGPIPE, SIG_IGN);
#ifdef ROSE_CONSUMER
   if (argc != 2 || getenv("LD_LIBRARY_PATH") || getenv("LIBGL_DRIVERS_PATH"))
      return 2;
   char *end = NULL;
   long fd = strtol(argv[1], &end, 10);
   if (*end || fd < 3 || fd > INT_MAX)
      return 2;
   struct sockaddr_storage peer = {0};
   socklen_t len = sizeof(peer);
   if (getpeername((int)fd, (struct sockaddr *)&peer, &len) || peer.ss_family != AF_UNIX)
      return 2;
   channel = (int)fd;
   alarm(30);
   int ok = session();
   close(channel);
   puts(ok ? "result=gm9446_consumer_ok" : "result=consumer_failed");
#else
   char dir[PATH_MAX];
   if (argc != 1 || !realpath(argv[0], dir))
      return 2;
   char *slash = strrchr(dir, '/');
   if (!slash || slash == dir)
      return 2;
   *slash = '\0';
   alarm(38);
   if (!start_pair(dir))
      return 2;
   int ok = !setenv("LIBGL_DRIVERS_PATH", dir, 1) &&
            !setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1) &&
            !setenv("GALLIUM_THREAD", "0", 1) && session();
   close(channel);
   int status = 0;
   pid_t reaped;
   do {
      reaped = waitpid(child, &status, 0);
   } while (reaped == -1 && errno == EINTR);
   if (reaped != child || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
      ok = 0;
   printf("stage=handoff buffers=%u sync_files=%u child_ok=%d\n", distinct, fences,
          reaped == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
   puts(ok ? "result=gm9446_bridge_ok" : "result=bridge_failed");
#endif
   return ok ? 0 : 4;
}
