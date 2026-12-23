/* SPDX-License-Identifier: MIT */
#ifndef ROSE_SHADER_H
#define ROSE_SHADER_H

#include <GLES2/gl2.h>
#include <stdio.h>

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

#endif
