/* SPDX-License-Identifier: MIT
 * Equivalent of the direct Vulkan pattern on two Android EGL backends.
 * Measure the real window output, not the GL back buffer before swapping.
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

#include "check_image.h"

enum { WIDTH = W, HEIGHT = H };

static void
check_pixels(const void *memory, unsigned stride, unsigned frame, unsigned *bad)
{
   struct check_result v = compare_image(memory,stride,frame);
   printf("stage=draw frame=%u expected=%u pixels=%u mismatches=%u mirrored=%u crc=%08"
          PRIx32 "\n",frame,v.covered,W*H,v.errors,v.mirrored,v.crc);
   *bad = v.errors;
}
#ifdef ROSE_SYSTEM_GLES
/* At 256 x 256 this EGL implementation can return the same backing store
 * immediately. Keep previous acquisitions alive while checking the next. */
#define ROSE_HELD_IMAGES 5
#endif
#include "rose_window.h"

static int
exercise(EGLDisplay dpy, EGLSurface surface)
{
   static const GLfloat points[] = {-1,-1, 3,-1, -1,3};
   static const char *vs =
      "#version 100\nattribute vec2 p;\n"
      "void main(){gl_Position=vec4(p,0.,1.);}\n";
   /* GLES 2.0 has no integer xor. Use two bits of exact-valued floats.
    * GL has the opposite fragment Y origin from the Vulkan test. */
   static const char *fs =
      "#version 100\nprecision highp float;\nuniform float phase;\n"
      "float exclusive(float a,float b){\n"
      "  return abs(mod(a,2.)-mod(b,2.))+2.*abs(floor(a*.5)-floor(b*.5));\n"
      "}\n"
      "void main(){\n"
      "  vec2 p=floor(vec2(gl_FragCoord.x,256.-gl_FragCoord.y));\n"
      "  vec2 s=mod(floor((p+phase*vec2(5.,3.))/vec2(32.,16.)),4.);\n"
      "  float n=exclusive(exclusive(s.x,s.y),mod(phase,4.));\n"
      "  vec3 c=n<.5?vec3(70.,26.,11.):n<1.5?vec3(128.,50.,25.):\n"
      "         n<2.5?vec3(233.,120.,57.):vec3(242.,230.,223.);\n"
      "  gl_FragColor=vec4(c/255.,1.);\n"
      "}\n";
   GLuint a = shader(GL_VERTEX_SHADER,vs), b = shader(GL_FRAGMENT_SHADER,fs);
   GLuint program = glCreateProgram(), vbo = 0;
   GLint linked = GL_FALSE;
   int ok = 0;
   if (!a || !b || !program)
      goto done;
   glAttachShader(program,a);
   glAttachShader(program,b);
   glBindAttribLocation(program,0,"p");
   glLinkProgram(program);
   glGetProgramiv(program,GL_LINK_STATUS,&linked);
   if (!linked)
      goto done;
   GLint phase = glGetUniformLocation(program,"phase");
   if (phase < 0)
      goto done;
   glUseProgram(program);
   glGenBuffers(1,&vbo);
   glBindBuffer(GL_ARRAY_BUFFER,vbo);
   glBufferData(GL_ARRAY_BUFFER,sizeof(points),points,GL_STATIC_DRAW);
   glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
   glEnableVertexAttribArray(0);
   glViewport(0,0,W,H);
   glDisable(GL_DITHER);
   glClearColor(3.f/255,1.f/255,0,1);
   for (unsigned frame = 0; frame <= DRAWS; ++frame) {
      unsigned bad = 0;
      glDisable(GL_SCISSOR_TEST);
      glClear(GL_COLOR_BUFFER_BIT);
      if (frame < DRAWS) {
         int x = (int)frame, y = (int)(3*frame%16);
         glScissor(x,y,W-2*x,H-2*y);
         glEnable(GL_SCISSOR_TEST);
         glUniform1f(phase,(float)frame);
         glDrawArrays(GL_TRIANGLES,0,3);
      }
      if (glGetError() != GL_NO_ERROR || !eglSwapBuffers(dpy,surface) ||
          !read_window(frame,&bad,NULL) || bad)
         goto done;
   }
   printf("stage=queue buffers=%u sync_files=%u stride=%u\n",buffers,sync_files,row_stride);
   ok = buffers >= 6;
done:
   glDisableVertexAttribArray(0);
   glDeleteBuffers(1,&vbo);
   glUseProgram(0);
   if (program) glDeleteProgram(program);
   if (a) glDeleteShader(a);
   if (b) glDeleteShader(b);
   return ok && glGetError() == GL_NO_ERROR;
}

int
main(int argc, char **argv)
{
   (void)argv;
   if (argc != 1)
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
   printf("stage=pattern driver=%s renderer=%s\n", driver, renderer);
   ok = exercise(dpy, surface);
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
#ifdef ROSE_SYSTEM_GLES
   release_held_images();
#endif
   if (reader)
      AImageReader_delete(reader);
   puts(ok ? "result=gm9446_pattern_ok" : "result=pattern_failed");
   return ok ? 0 : 4;
}
