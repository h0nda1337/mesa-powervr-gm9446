/* SPDX-License-Identifier: MIT
 * Off-screen EGL + GLES exercise for a private Mesa/Zink bundle on Android.
 * No Android window, input events, system settings or frame dumps.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH = 64, HEIGHT = 64, NPIXELS = WIDTH * HEIGHT };
static const GLubyte texels[4][4] = {
   {0x03, 0x01, 0x00, 0xff}, {0x80, 0x32, 0x19, 0xff},
   {0xe9, 0x78, 0x39, 0xff}, {0xf2, 0xe6, 0xdf, 0xff}
};
static GLubyte pixels[NPIXELS][4];

static GLuint
shader(GLenum type, const char *source)
{
   GLuint id = glCreateShader(type);
   if (!id)
      return 0;
   glShaderSource(id, 1, &source, NULL);
   glCompileShader(id);
   GLint compiled = GL_FALSE;
   glGetShaderiv(id, GL_COMPILE_STATUS, &compiled);
   if (!compiled) {
      char log[512] = {0};
      glGetShaderInfoLog(id, sizeof(log), NULL, log);
      fprintf(stderr, "stage=shader type=0x%x error=%s\n", type, log);
      glDeleteShader(id);
      return 0;
   }
   return id;
}

static int
exercise(void)
{
   static const GLfloat triangle[] = { -1, -1, 3, -1, -1, 3 };
   const char *vs =
      "#version 100\n"
      "attribute vec2 pos;\n"
      "void main() { gl_Position = vec4(pos,0.0,1.0); }\n";
   const char *fs =
      "#version 100\n"
      "precision mediump float;\n"
      "uniform sampler2D image;\n"
      "uniform vec2 flip;\n"
      "void main() {\n"
      "  vec2 uv = gl_FragCoord.xy / vec2(64.0,64.0);\n"
      "  gl_FragColor = texture2D(image, mix(uv,vec2(1.0)-uv,flip));\n"
      "}\n";
   GLuint v = shader(GL_VERTEX_SHADER, vs);
   GLuint f = shader(GL_FRAGMENT_SHADER, fs);
   GLuint program = glCreateProgram(), texture = 0, vertices = 0;
   int ok = 0;
   if (!v || !f || !program)
      goto done;
   glAttachShader(program, v);
   glAttachShader(program, f);
   glBindAttribLocation(program, 0, "pos");
   glLinkProgram(program);
   GLint linked = GL_FALSE;
   glGetProgramiv(program, GL_LINK_STATUS, &linked);
   if (!linked) {
      char log[512] = {0};
      glGetProgramInfoLog(program, sizeof(log), NULL, log);
      fprintf(stderr, "stage=link error=%s\n", log);
      goto done;
   }
   glUseProgram(program);
   GLint sampler = glGetUniformLocation(program, "image");
   GLint flip = glGetUniformLocation(program, "flip");
   if (sampler < 0 || flip < 0)
      goto done;
   glUniform1i(sampler, 0);
   glGenBuffers(1, &vertices);
   glBindBuffer(GL_ARRAY_BUFFER, vertices);
   glBufferData(GL_ARRAY_BUFFER, sizeof(triangle), triangle, GL_STATIC_DRAW);
   glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
   glEnableVertexAttribArray(0);
   glActiveTexture(GL_TEXTURE0);
   glGenTextures(1, &texture);
   glBindTexture(GL_TEXTURE_2D, texture);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
   glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
   glDisable(GL_DITHER);
   glViewport(0, 0, WIDTH, HEIGHT);
   glClearColor(0.0f, 1.0f, 0.0f, 1.0f);
   puts("stage=draw shader=GLSL_ES_100 texture=RGBA8_2x2");
   for (unsigned frame = 0; frame < 4; ++frame) {
      glUniform2f(flip, frame & 1, frame >> 1);
      glClear(GL_COLOR_BUFFER_BIT);
      glDrawArrays(GL_TRIANGLES, 0, 3);
      glFinish();
      memset(pixels, 0x55, sizeof(pixels));
      glReadPixels(0, 0, WIDTH, HEIGHT, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
      GLenum err = glGetError();
      if (err != GL_NO_ERROR) {
         fprintf(stderr, "stage=gles frame=%u error=0x%x\n", frame, err);
         goto done;
      }
      unsigned mismatch = 0;
      for (unsigned i = 0; i < NPIXELS; ++i) {
         unsigned q = (i % WIDTH >= WIDTH / 2) + 2 * (i / WIDTH >= HEIGHT / 2);
         if (memcmp(pixels[i], texels[q ^ frame], 4))
            ++mismatch;
      }
      printf("stage=gles frame=%u pixels=%d mismatches=%u\n", frame, NPIXELS, mismatch);
      if (mismatch)
         goto done;
   }
   ok = 1;
done:
   glDisableVertexAttribArray(0);
   glDeleteBuffers(1, &vertices);
   glDeleteTextures(1, &texture);
   glUseProgram(0);
   if (program) glDeleteProgram(program);
   if (v) glDeleteShader(v);
   if (f) glDeleteShader(f);
   return ok;
}

int
main(int argc, char **argv)
{
   setvbuf(stdout, NULL, _IONBF, 0);
   puts("stage=start frontend=egl driver=zink mesa=22.1.7");
   char path[PATH_MAX];
   if (argc != 1 || !realpath(argv[0], path))
      return 2;
   char *slash = strrchr(path, '/');
   if (!slash || slash == path)
      return 2;
   *slash = '\0';
   if (setenv("LIBGL_DRIVERS_PATH", path, 1) ||
       setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1) ||
       setenv("GALLIUM_THREAD", "0", 1))
      return 2;

   EGLDisplay dpy = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
   EGLSurface surface = EGL_NO_SURFACE;
   EGLContext ctx = EGL_NO_CONTEXT;
   EGLint major, minor, count = 0;
   EGLConfig config;
   int ok = 0;
   if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &major, &minor)) {
      fprintf(stderr, "stage=initialize egl_error=0x%x\n", eglGetError());
      return 3;
   }
   const char *vendor = eglQueryString(dpy, EGL_VENDOR);
   printf("stage=egl version=%d.%d vendor=%s\n", major, minor, vendor ? vendor : "(null)");
   if (!vendor || !strstr(vendor, "Mesa") || !eglBindAPI(EGL_OPENGL_ES_API))
      goto done;
   EGLint attrs[] = {
      EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
      EGL_NONE
   };
   if (!eglChooseConfig(dpy, attrs, &config, 1, &count) || count != 1)
      goto done;
   EGLint buffer[] = {EGL_WIDTH, WIDTH, EGL_HEIGHT, HEIGHT, EGL_NONE};
   EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
   surface = eglCreatePbufferSurface(dpy, config, buffer);
   ctx = eglCreateContext(dpy, config, EGL_NO_CONTEXT, context);
   if (surface == EGL_NO_SURFACE || ctx == EGL_NO_CONTEXT ||
       !eglMakeCurrent(dpy, surface, surface, ctx))
      goto done;
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   printf("stage=context renderer=%s version=%s\n",
          renderer ? renderer : "(null)", version ? version : "(null)");
   if (!renderer || !strstr(renderer, "zink (PowerVR Rogue GM9446)") ||
       !version || !strstr(version, "OpenGL ES") || !strstr(version, "Mesa 22.1.7"))
      goto done;
   ok = exercise();
done:
   if (!ok)
      fprintf(stderr, "stage=cleanup egl_error=0x%x\n", eglGetError());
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
   puts(ok ? "result=gm9446_egl_gles_ok" : "result=egl_failed");
   return ok ? 0 : 4;
}
