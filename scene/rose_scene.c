/* SPDX-License-Identifier: MIT
 * BLOODROSE. A 3D rose, indexed petal meshes and a vector dial.
 * This exact renderer is linked into both the headless test and the activity.
 */
#include "rose_scene.h"
#include "../demo/rose_shader.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define TAU 6.28318530718f
#define PI 3.14159265359f
enum { SEG = 30, ROW = 20, RINGS = 8, MAX_PETALS = 48, MAX_INK = 30000 };
struct vec { float x, y, z; };
struct vertex { struct vec p, n; float u, v, layer; };
struct stroke { float x, y, radius, tone, along, edge, half_length; };
struct rose_scene {
   EGLDisplay dpy;
   EGLContext ctx;
   EGLSurface surface;
   int w, h, depth;
   GLuint bg, bloom, ink, dial, base;
   GLuint quad, petals, indices, strokes;
   int ne, ns;
   GLint bsize, size, btime, psize, pmotion, ptilt, isize;
};

static _Thread_local const char *problem = "none";
static int fail(const char *s) { problem = s; return 0; }
const char *rose_error(void) { return problem; }
int rose_triangles(const struct rose_scene *s) { return s->ne / 3; }
int rose_depth(const struct rose_scene *s) { return s->depth; }
int rose_width(const struct rose_scene *s) { return s->w; }
int rose_height(const struct rose_scene *s) { return s->h; }

static struct vec
minus(struct vec a, struct vec b)
{
   return (struct vec){a.x - b.x, a.y - b.y, a.z - b.z};
}

static struct vec
normal(struct vec a, struct vec b)
{
   struct vec p = {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
   float len = sqrtf(p.x*p.x + p.y*p.y + p.z*p.z);
   if (len < 1e-5f)
      return (struct vec){0, 0, 1};
   return (struct vec){p.x/len, p.y/len, p.z/len};
}

static const int count[RINGS] = {8, 7, 6, 5, 5, 4, 3, 3};
static const float scale[RINGS] = {1, .84f, .67f, .51f, .37f, .255f, .16f, .086f};

static struct vec
petal(unsigned ring, unsigned leaf, float u, float v)
{
   float s = scale[ring], phase = leaf * 2.61f + ring * 2.39996f;
   float width = (PI / count[ring]) * (1.16f + .26f * sinf(PI*v));
   float theta = TAU * leaf / count[ring] + ring * 2.39996f + width * u;
   theta += (.65f + .31f*(1-s)) * (v-.52f) + .08f * sinf(3.1f*u + phase) * v;
   float rim = sinf(6.3f*u+phase) + .48f*sinf(13*u + 1.7f*phase);
   float r = 398*s * (.055f + .945f*sinf(1.36f*v)) *
             (1 - .26f*u*u + .031f*sinf(phase) + .027f*rim*v*v);
   float z = (1-s)*236 + (v-.78f)*s*186 + s*(26*u-35*u*u);
   z += s*(47*sinf(PI*v) + v*v*(9*rim + 16*sinf(3*u+phase)));
   return (struct vec){r*cosf(theta), r*sinf(theta), z};
}

static int
build_bloom(struct rose_scene *s)
{
   unsigned nv = 0, ni = 0;
   size_t max = MAX_PETALS * (SEG+1) * (ROW+1);
   struct vertex *vertices = calloc(max, sizeof(*vertices));
   uint16_t *indices = calloc(MAX_PETALS * SEG * ROW * 6, sizeof(*indices));
   if (!vertices || !indices) {
      free(vertices);
      free(indices);
      return fail("mesh_alloc");
   }
   for (unsigned ring = 0; ring < RINGS; ++ring) {
      for (int leaf = 0; leaf < count[ring]; ++leaf) {
         unsigned base = nv;
         if (base + (ROW+1)*(SEG+1) > max || max > UINT16_MAX) {
            free(vertices);
            free(indices);
            return fail("mesh_bounds");
         }
         for (unsigned j = 0; j <= ROW; ++j) {
            float v = (float)j / ROW;
            for (unsigned i = 0; i <= SEG; ++i) {
               float u = 2.0f*i/SEG - 1;
               struct vec p = petal(ring,leaf,u,v);
               struct vec du = minus(petal(ring,leaf,u+.001f,v), petal(ring,leaf,u-.001f,v));
               struct vec dv = minus(petal(ring,leaf,u,v+.001f), petal(ring,leaf,u,v-.001f));
               vertices[nv++] = (struct vertex){p,normal(dv,du),u,v,scale[ring]};
               if (i < SEG && j < ROW) {
                  unsigned k = base + j*(SEG+1) + i;
                  indices[ni++] = k;
                  indices[ni++] = k+SEG+1;
                  indices[ni++] = k+1;
                  indices[ni++] = k+1;
                  indices[ni++] = k+SEG+1;
                  indices[ni++] = k+SEG+2;
               }
            }
         }
      }
   }
   glGenBuffers(1,&s->petals);
   glBindBuffer(GL_ARRAY_BUFFER,s->petals);
   glBufferData(GL_ARRAY_BUFFER,nv*sizeof(*vertices),vertices,GL_STATIC_DRAW);
   glGenBuffers(1,&s->indices);
   glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,s->indices);
   glBufferData(GL_ELEMENT_ARRAY_BUFFER,ni*sizeof(*indices),indices,GL_STATIC_DRAW);
   free(vertices);
   free(indices);
   s->ne = ni;
   return glGetError() == GL_NO_ERROR || fail("mesh_upload");
}

static const char *background_vs =
   "#version 100\nattribute vec2 p;\n"
   "void main(){gl_Position=vec4(p,0.,1.);}\n";
static const char *background_fs =
   "#version 100\nprecision highp float;\nuniform vec2 size;\n"
   "float disk(float d,float r){return 1.0-smoothstep(r-1.0,r+1.0,d);}\n"
   "void main(){\n"
   "  float zoom=max(1080.0/size.x,2180.0/size.y);\n"
   "  vec2 p=(gl_FragCoord.xy-size*0.5)*zoom;\n"
   "  float d=length(p);\n"
   "  vec2 halo=(p-vec2(-72.,85.))*vec2(1.0,0.83);\n"
   "  vec3 c=mix(vec3(3.,1.,0.),vec3(41.,17.,7.),exp(-dot(halo,halo)/320000.0));\n"
   "  c+=vec3(32.,10.,4.)*exp(-abs(d-320.)/136.0);\n"
   "  float lines=0.28*disk(abs(d-458.),0.75)+0.12*disk(abs(d-491.),0.52);\n"
   "  c=mix(c,vec3(233.,120.,57.),lines);\n"
   "  float noise=fract(52.982*fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715))));\n"
   "  gl_FragColor=vec4((c+vec3((noise-.5)*2.0))/255.,1.0);\n"
   "}\n";
static const char *dial_vs =
   "#version 100\nattribute vec2 p;\nuniform vec2 size;\nuniform vec4 orbit;\n"
   "varying vec2 uv;\nvarying vec4 offset;\n"
   "void main(){\n"
   "  gl_Position=vec4(p,0.,1.);\n"
   "  uv=0.5*p+0.5;\n"
   "  vec2 q=p*0.5*size*max(1080.0/size.x,2180.0/size.y);\n"
   "  offset=q.xyxy-orbit*vec4(458.,458.,491.,491.);\n"
   "}\n";
static const char *dial_fs =
   "#version 100\nprecision highp float;\nvarying vec2 uv;\nvarying vec4 offset;\n"
   "uniform highp sampler2D base;\n"
   "float disk(float d,float r){return 1.0-smoothstep(r-1.0,r+1.0,d);}\n"
   "void main(){\n"
   "  vec3 c=texture2D(base,uv).rgb;\n"
   "  vec2 u=offset.xy, v=offset.zw;\n"
   "  if(dot(u,u)<10000.) {\n"
   "    float a=length(u);\n"
   "    c+=vec3(121.,49.,21.)/255.*exp(-a/19.0)*(1.-smoothstep(64.,100.,a));\n"
   "    c=mix(c,vec3(242.,230.,223.)/255.,disk(a,6.0));\n"
   "  }\n"
   "  if(dot(v,v)<10000.) {\n"
   "    float b=length(v);\n"
   "    c+=vec3(78.,32.,14.)/255.*exp(-b/14.0)*(1.-smoothstep(64.,100.,b));\n"
   "    c=mix(c,vec3(233.,120.,57.)/255.,disk(b,4.5));\n"
   "  }\n"
   "  gl_FragColor=vec4(c,1.);\n"
   "}\n";

static const char *petal_vs =
   "#version 100\nattribute vec3 p,n,uvs;\nuniform vec2 size;\n"
   "uniform vec4 motion;\nuniform vec4 tilt;\nvarying vec3 nv,tex;\n"
   "vec3 spin(vec3 v){\n"
   "  v.xy=mat2(motion.x,motion.y,-motion.y,motion.x)*v.xy;\n"
   "  v.xz=mat2(tilt.x,tilt.y,-tilt.y,tilt.x)*v.xz;\n"
   "  v.yz=mat2(tilt.z,tilt.w,-tilt.w,tilt.z)*v.yz;\n"
   "  return v;\n"
   "}\n"
   "void main(){\n"
   "  vec3 q=p; q.z-=98.;\n"
   "  q.xy*=1.+motion.z*uvs.y*uvs.z;\n"
   "  q.z+=motion.w*uvs.y*uvs.y*uvs.z;\n"
   "  q=spin(q);\n"
   "  float scale=min(size.x/1080.,size.y/2180.);\n"
   "  float w=1.-q.z/2500.;\n"
   "  gl_Position=vec4(q.xy*scale*2./size,-q.z/500.,w);\n"
   "  nv=spin(n); tex=uvs;\n"
   "}\n";
static const char *petal_fs =
   "#version 100\nprecision highp float;\nvarying vec3 nv,tex;\n"
   "void main(){\n"
   "  vec3 N=normalize(nv); if(N.z<0.) N=-N;\n"
   "  float v=tex.y;\n"
   "  float a=max(0.,dot(N,vec3(-.532,.65,.54)));\n"
   "  float b=max(0.,dot(N,vec3(.69,-.62,.36)));\n"
   "  float spec=pow(max(dot(N,vec3(-.303,.371,.877)),0.),21.);\n"
   "  float rim=pow(1.-N.z,3.);\n"
   "  float lip=smoothstep(.925,1.,v);\n"
   "  float vein=0.022*sin(87.*tex.x+v*1.8)+0.015*sin(39.*tex.x-v*4.1);\n"
   "  vec3 deep=vec3(21.,9.,3.);\n"
   "  vec3 c=mix(deep,vec3(128.,50.,25.),v*(.30+.60*a+.28*b));\n"
   "  c+=vec3(233.,120.,57.)*(.45*a*a+.15*b+vein)*v;\n"
   "  c*=.18+.82*smoothstep(.18,.96,v);\n"
   "  c+=v*(spec*vec3(87.,57.,37.)+rim*vec3(116.,44.,20.));\n"
   "  c=mix(c,vec3(233.,120.,57.),lip*(.36+.53*a));\n"
   "  gl_FragColor=vec4(c/255.,1.);\n"
   "}\n";

/* The dial and lettering are generated here. Coordinates are in a portrait
 * design space. Signed distance to each finite segment rounds the joins. */
static const char *ink_vs =
   "#version 100\nattribute vec2 p,n;\nattribute vec3 uvs;\n"
   "uniform vec2 size;\nvarying vec2 tint;\nvarying vec3 d;\n"
   "void main(){\n"
   "  float scale=min(size.x/1080.,size.y/2180.);\n"
   "  gl_Position=vec4(p*scale*2./size,0.,1.);\n"
   "  tint=n; d=uvs;\n"
   "}\n";
static const char *ink_fs =
   "#version 100\nprecision highp float;\nvarying vec2 tint;\nvarying vec3 d;\n"
   "void main(){\n"
   "  float delta=length(vec2(max(abs(d.x)-d.z,0.),d.y));\n"
   "  float alpha=1.-smoothstep(tint.x-.78,tint.x+.78,delta);\n"
   "  vec3 c=mix(vec3(233.,120.,57.),vec3(242.,230.,223.),clamp(tint.y,0.,1.));\n"
   "  if(tint.y>1.5) c=vec3(195.,170.,160.);\n"
   "  gl_FragColor=vec4(c/255.,alpha*min(1.,tint.y+1.));\n"
   "}\n";

struct pen {
   struct stroke *v;
   int length;
   float radius, tone;
};

static void
line(struct pen *pen, float x, float y, float x2, float y2)
{
   float len = hypotf(x2-x,y2-y);
   if (len < .001f || pen->length < 0)
      return;
   if (pen->length + 6 > MAX_INK) {
      pen->length = -1;
      return;
   }
   float dx = (x2-x)/len, dy = (y2-y)/len, radius = pen->radius + 1;
   static const int corners[] = {0,1,2,2,1,3};
   for (int i = 0; i < 6; ++i) {
      float u = (corners[i] & 1) ? len+radius : -radius;
      float v = (corners[i] & 2) ? radius : -radius;
      pen->v[pen->length++] = (struct stroke){
         x+dx*u-dy*v, y+dy*u+dx*v, pen->radius, pen->tone, u-.5f*len, v, .5f*len};
   }
}

/* 6 x 9 grid. Q carries one quadratic control point and its end. */
static const char *
glyph(char c)
{
   switch (c) {
   case 'A': return "003960 1454";
   case 'B': return "000939Q5957Q5535Q6562Q603000 0535";
   case 'D': return "000929Q696564Q602000";
   case 'E': return "69090060 0555";
   case 'G': return "68Q5939Q090603Q0030Q60636434";
   case 'I': return "3039";
   case 'K': return "0009 0369 2460";
   case 'L': return "090060";
   case 'M': return "0009346960";
   case 'N': return "00096069";
   case 'O': return "30Q000306Q0939Q696663Q6030";
   case 'P': return "000939Q6967Q643404";
   case 'R': return "000939Q6967Q643404 3460";
   case 'S': return "68Q5939Q0907Q0535Q6462Q6030Q1001";
   case 'V': return "093069";
   case 'W': return "0910355069";
   case 'Z': return "09690060";
   case '4': return "5059 590363";
   case '6': return "58Q4939Q09040403Q0030Q6062Q6535Q1503";
   case '9': return "11Q2030Q606566Q6939Q0907Q0434Q5466";
   default: return "";
   }
}

static void
letter(struct pen *pen, const char *s, float x, float y, float unit)
{
   float a = 0, b = 0;
   int move = 1;
   while (*s) {
      if (*s == ' ') {
         ++s;
         move = 1;
         continue;
      }
      int curve = *s == 'Q';
      if (curve)
         ++s;
      float c = x + unit*(s[0]-'0'), d = y + unit*(s[1]-'0');
      s += 2;
      if (curve) {
         float e = x + unit*(s[0]-'0'), f = y + unit*(s[1]-'0'), g = a, h = b;
         s += 2;
         for (int i = 1; i <= 10; ++i) {
            float u = i*.1f, v = 1-u;
            float j = g*v*v+2*u*v*c+u*u*e, k = h*v*v+2*u*v*d+u*u*f;
            line(pen,a,b,j,k);
            a = j;
            b = k;
         }
      } else {
         if (!move)
            line(pen,a,b,c,d);
         a = c;
         b = d;
      }
      move = 0;
   }
}

static void
word(struct pen *pen, const char *s, float cx, float cy, float unit, float step)
{
   float x = cx - ((strlen(s)-1)*step + 6*unit)/2;
   for (; *s; ++s, x += step)
      letter(pen,glyph(*s),x,cy-4.5f*unit,unit);
}

static void
diamond(struct pen *p, float cy, float w, float h)
{
   line(p,0,cy+h,w,cy);
   line(p,w,cy,0,cy-h);
   line(p,0,cy-h,-w,cy);
   line(p,-w,cy,0,cy+h);
}

static int
build_ink(struct rose_scene *s)
{
   struct pen p = {calloc(MAX_INK,sizeof(struct stroke)),0,.8f,-.5f};
   if (!p.v)
      return fail("ink_alloc");
   for (int i = 0; i < 72; ++i) {
      float a = i*TAU/72, u = cosf(a), v = sinf(a);
      int major = i % 6 == 0;
      float r = major ? 475 : 485;
      p.radius = major ? 1.45f : .72f;
      p.tone = major ? -.14f : -.46f;
      line(&p,r*u,r*v,491*u,491*v);
   }
   p.tone = 0;
   p.radius = 1.75f;
   diamond(&p,900,16,31);
   diamond(&p,900,31,16);
   line(&p,0,897,0,903);
   p.tone = -.52f;
   p.radius = .85f;
   line(&p,-172,900,-61,900);
   line(&p,61,900,172,900);
   p.tone = 1;
   p.radius = 3.4f;
   word(&p,"BLOODROSE",0,749,8.2f,85.0f);
   p.tone = 0;
   p.radius = 2.45f;
   word(&p,"MESA",-153,-696,4.9f,55.0f);
   word(&p,"ZINK",153,-696,4.9f,55.0f);
   p.radius = 1.8f;
   diamond(&p,-696,7,13);
   p.tone = 2;
   p.radius = 1.48f;
   word(&p,"POWERVR  GM9446",0,-794,2.94f,34.5f);
   p.radius = 1.3f;
   p.tone = -.45f;
   line(&p,-32,-909,32,-909);
   if (p.length < 0) {
      free(p.v);
      return fail("ink_bounds");
   }
   s->ns = p.length;
   glGenBuffers(1,&s->strokes);
   glBindBuffer(GL_ARRAY_BUFFER,s->strokes);
   glBufferData(GL_ARRAY_BUFFER,p.length*sizeof(struct stroke),p.v,GL_STATIC_DRAW);
   free(p.v);
   return glGetError() == GL_NO_ERROR || fail("ink_upload");
}

static GLuint
link_program(const char *vs, const char *fs)
{
   GLuint v = shader(GL_VERTEX_SHADER,vs), f = shader(GL_FRAGMENT_SHADER,fs);
   GLuint id = glCreateProgram();
   GLint ok = GL_FALSE;
   if (id && v && f) {
      glAttachShader(id,v);
      glAttachShader(id,f);
      glBindAttribLocation(id,0,"p");
      glBindAttribLocation(id,1,"n");
      glBindAttribLocation(id,2,"uvs");
      glLinkProgram(id);
      glGetProgramiv(id,GL_LINK_STATUS,&ok);
   }
   if (!ok && id) {
      char log[512] = {0};
      glGetProgramInfoLog(id,sizeof(log),NULL,log);
      fprintf(stderr,"stage=link error=%s\n",log);
      glDeleteProgram(id);
      id = 0;
   }
   if (v) glDeleteShader(v);
   if (f) glDeleteShader(f);
   return id;
}

#define ATTR(slot, components, type, member) \
   glVertexAttribPointer(slot,components,GL_FLOAT,GL_FALSE,sizeof(struct type), \
                         (const void *)offsetof(struct type,member))

/* Render the time-invariant portion once. No pixel upload or CPU readback. */
static int
draw_backplate(struct rose_scene *s)
{
   GLuint fbo = 0;
   glActiveTexture(GL_TEXTURE0);
   glGenTextures(1,&s->base);
   glBindTexture(GL_TEXTURE_2D,s->base);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
   glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
   glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,s->w,s->h,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
   glGenFramebuffers(1,&fbo);
   glBindFramebuffer(GL_FRAMEBUFFER,fbo);
   glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,s->base,0);
   if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      glBindFramebuffer(GL_FRAMEBUFFER,0);
      glDeleteFramebuffers(1,&fbo);
      return fail("backplate_target");
   }
   glUseProgram(s->bg);
   glUniform2f(s->bsize,s->w,s->h);
   glBindBuffer(GL_ARRAY_BUFFER,s->quad);
   glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
   glDrawArrays(GL_TRIANGLES,0,3);
   glEnableVertexAttribArray(1);
   glEnableVertexAttribArray(2);
   glEnable(GL_BLEND);
   glUseProgram(s->ink);
   glUniform2f(s->isize,s->w,s->h);
   glBindBuffer(GL_ARRAY_BUFFER,s->strokes);
   ATTR(0,2,stroke,x);
   ATTR(1,2,stroke,radius);
   ATTR(2,3,stroke,along);
   glDrawArrays(GL_TRIANGLES,0,s->ns);
   glDisableVertexAttribArray(1);
   glDisableVertexAttribArray(2);
   glDisable(GL_BLEND);
   glBindFramebuffer(GL_FRAMEBUFFER,0);
   glDeleteFramebuffers(1,&fbo);
   glUseProgram(s->dial);
   GLint location = glGetUniformLocation(s->dial,"base");
   if (location < 0)
      return fail("backplate_sampler");
   glUniform1i(location,0);
   return glGetError() == GL_NO_ERROR || fail("backplate_draw");
}

static int
prepare(struct rose_scene *s)
{
   static const GLfloat screen[] = {-1,-1, 3,-1, -1,3};
   s->bg = link_program(background_vs,background_fs);
   s->dial = link_program(dial_vs,dial_fs);
   s->bloom = link_program(petal_vs,petal_fs);
   s->ink = link_program(ink_vs,ink_fs);
   if (!s->bg || !s->bloom || !s->ink || !s->dial)
      return fail("program");
   s->bsize = glGetUniformLocation(s->bg,"size");
   s->size = glGetUniformLocation(s->dial,"size");
   s->btime = glGetUniformLocation(s->dial,"orbit");
   s->psize = glGetUniformLocation(s->bloom,"size");
   s->pmotion = glGetUniformLocation(s->bloom,"motion");
   s->ptilt = glGetUniformLocation(s->bloom,"tilt");
   s->isize = glGetUniformLocation(s->ink,"size");
   if (s->size < 0 || s->bsize < 0 || s->btime < 0 || s->psize < 0 || s->pmotion < 0 ||
       s->ptilt < 0 || s->isize < 0)
      return fail("uniform");
   glGenBuffers(1,&s->quad);
   glBindBuffer(GL_ARRAY_BUFFER,s->quad);
   glBufferData(GL_ARRAY_BUFFER,sizeof(screen),screen,GL_STATIC_DRAW);
   glDisable(GL_DITHER);
   glDisable(GL_CULL_FACE);
   glEnableVertexAttribArray(0);
   glDepthFunc(GL_LEQUAL);
   glBlendFuncSeparate(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
   glClearColor(0,0,0,1);
   glClearDepthf(1);
   return build_bloom(s) && build_ink(s) && draw_backplate(s);
}

static int
attach_window(struct rose_scene *s, ANativeWindow *window)
{
   s->dpy = eglGetPlatformDisplay(EGL_PLATFORM_ANDROID_KHR,NULL,NULL);
   if (s->dpy == EGL_NO_DISPLAY || !eglInitialize(s->dpy,NULL,NULL)) {
      s->dpy = EGL_NO_DISPLAY;
      return fail("egl_initialize");
   }
   const char *vendor = eglQueryString(s->dpy,EGL_VENDOR);
   if (!vendor || !strstr(vendor,"Mesa") || !eglBindAPI(EGL_OPENGL_ES_API))
      return fail("egl_vendor");
   const EGLint attrs[] = {
      EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
      EGL_DEPTH_SIZE, 16, EGL_NONE
   };
   EGLConfig config;
   EGLint n = 0;
   if (!eglChooseConfig(s->dpy,attrs,&config,1,&n) || n != 1)
      return fail("depth_config");
   s->surface = eglCreateWindowSurface(s->dpy,config,window,NULL);
   if (s->surface == EGL_NO_SURFACE)
      return fail("window_surface");
   const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
   s->ctx = eglCreateContext(s->dpy,config,EGL_NO_CONTEXT,context);
   if (s->ctx == EGL_NO_CONTEXT ||
       !eglMakeCurrent(s->dpy,s->surface,s->surface,s->ctx))
      return fail("egl_context");
   const char *renderer = (const char *)glGetString(GL_RENDERER);
   const char *version = (const char *)glGetString(GL_VERSION);
   if (!renderer || strcmp(renderer,"zink (PowerVR Rogue GM9446)") ||
       !version || strcmp(version,"OpenGL ES 2.0 Mesa 22.1.7"))
      return fail("backend");
   if (!eglQuerySurface(s->dpy,s->surface,EGL_WIDTH,&s->w) ||
       !eglQuerySurface(s->dpy,s->surface,EGL_HEIGHT,&s->h) || s->w <= 0 || s->h <= 0)
      return fail("dimensions");
   glGetIntegerv(GL_DEPTH_BITS,&s->depth);
   if (s->depth < 16 || glGetError() != GL_NO_ERROR)
      return fail("depth_bits");
   glViewport(0,0,s->w,s->h);
   return prepare(s);
}

struct rose_scene *
rose_open(ANativeWindow *window, const char *directory)
{
   problem = "none";
   if (!window || !directory || directory[0] != '/' || strchr(directory,':') ||
       setenv("LIBGL_DRIVERS_PATH",directory,1) ||
       setenv("MESA_LOADER_DRIVER_OVERRIDE","zink",1) ||
       setenv("GALLIUM_THREAD","0",1)) {
      fail("library_directory");
      return NULL;
   }
   struct rose_scene *s = calloc(1,sizeof(*s));
   if (!s) {
      fail("scene_alloc");
      return NULL;
   }
   if (!attach_window(s,window)) {
      rose_close(s);
      return NULL;
   }
   return s;
}

int
rose_present(struct rose_scene *s, float t)
{
   if (!s || !isfinite(t))
      return fail("invalid_frame");
   float a = .56f*t+.55f, b = -.32f*t+3.7f, breathing = sinf(t*1.35f);
   glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
   glUseProgram(s->dial);
   glUniform2f(s->size,s->w,s->h);
   glUniform4f(s->btime,cosf(a),sinf(a),cosf(b),sinf(b));
   glBindBuffer(GL_ARRAY_BUFFER,s->quad);
   glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,NULL);
   glDrawArrays(GL_TRIANGLES,0,3);

   glEnable(GL_DEPTH_TEST);
   glUseProgram(s->bloom);
   glUniform2f(s->psize,s->w,s->h);
   float u = .15f*sinf(.72f*t), v = .14f*cosf(.59f*t), z = .16f*t;
   glUniform4f(s->pmotion,cosf(z),sinf(z),.039f*breathing,7.f*breathing);
   glUniform4f(s->ptilt,cosf(u),sinf(u),cosf(v),sinf(v));
   glBindBuffer(GL_ARRAY_BUFFER,s->petals);
   glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,s->indices);
   glEnableVertexAttribArray(1);
   glEnableVertexAttribArray(2);
   ATTR(0,3,vertex,p);
   ATTR(1,3,vertex,n);
   ATTR(2,3,vertex,u);
   glDrawElements(GL_TRIANGLES,s->ne,GL_UNSIGNED_SHORT,NULL);
   glDisable(GL_DEPTH_TEST);

   glDisableVertexAttribArray(1);
   glDisableVertexAttribArray(2);
   if (glGetError() != GL_NO_ERROR)
      return fail("draw");
   if (!eglSwapBuffers(s->dpy,s->surface))
      return fail("swap");
   return 1;
}

int
rose_close(struct rose_scene *s)
{
   if (!s)
      return 1;
   int ok = 1;
   if (s->dpy != EGL_NO_DISPLAY) {
      if (s->ctx != EGL_NO_CONTEXT && eglGetCurrentContext() == s->ctx) {
         glUseProgram(0);
         const GLuint ids[] = {s->quad,s->petals,s->indices,s->strokes};
         glDeleteBuffers(4,ids);
         if (s->bg) glDeleteProgram(s->bg);
         if (s->dial) glDeleteProgram(s->dial);
         glDeleteTextures(1,&s->base);
         if (s->bloom) glDeleteProgram(s->bloom);
         if (s->ink) glDeleteProgram(s->ink);
         if (glGetError() != GL_NO_ERROR)
            ok = 0;
         if (!eglMakeCurrent(s->dpy,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT))
            ok = 0;
      }
      if (s->ctx != EGL_NO_CONTEXT && !eglDestroyContext(s->dpy,s->ctx))
         ok = 0;
      if (s->surface != EGL_NO_SURFACE && !eglDestroySurface(s->dpy,s->surface))
         ok = 0;
      if (!eglTerminate(s->dpy))
         ok = 0;
   }
   if (!eglReleaseThread())
      ok = 0;
   free(s);
   if (!ok && !strcmp(problem,"none"))
      fail("cleanup");
   return ok;
}
