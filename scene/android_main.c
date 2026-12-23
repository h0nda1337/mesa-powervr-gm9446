/* SPDX-License-Identifier: MIT
 * Timed portrait test. Only the activity's foreground window is rendered.
 */
#define _GNU_SOURCE 1
#include "rose_scene.h"
#include "rose_clock.h"
#include <android/log.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <limits.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#define REPORT(...) __android_log_print(ANDROID_LOG_INFO,"BloodRoseMesa",__VA_ARGS__)

enum { DEMO_SECONDS = 45 };
struct panel {
   struct rose_scene *scene;
   char directory[PATH_MAX];
   struct rose_clock clock;
   uint64_t start;
   unsigned frames;
   int active, focused, done, keep_on;
};

/* The demo can outlast the user's idle timeout. Keep only this visible,
 * focused window awake. Never change Android's device-wide timeout. */
static void
update_screen(struct android_app *app)
{
   struct panel *p = app->userData;
   int on = p->scene && p->active && p->focused && !p->done;
   if (on == p->keep_on)
      return;
   p->keep_on = on;
   ANativeActivity_setWindowFlags(app->activity, on ? AWINDOW_FLAG_KEEP_SCREEN_ON : 0,
                                  on ? 0 : AWINDOW_FLAG_KEEP_SCREEN_ON);
   REPORT("stage=window keep_screen_on=%d",on);
}

static uint64_t
clock_ns(void)
{
   struct timespec now;
   if (clock_gettime(CLOCK_MONOTONIC,&now))
      return 0;
   return (uint64_t)now.tv_sec*1000000000 + now.tv_nsec;
}

static void
finish(struct android_app *app, const char *reason)
{
   struct panel *p = app->userData;
   if (p->done)
      return;
   p->done = 1;
   update_screen(app);
   REPORT("stage=finish reason=%s swaps=%u missed=%u",reason,p->frames,p->clock.missed);
   ANativeActivity_finish(app->activity);
}

static void
release(struct android_app *app)
{
   struct panel *p = app->userData;
   if (!rose_close(p->scene))
      finish(app,rose_error());
   p->scene = NULL;
}

static void
command(struct android_app *app, int32_t cmd)
{
   struct panel *p = app->userData;
   switch (cmd) {
   case APP_CMD_INIT_WINDOW:
      release(app);
      if (p->done || !app->window)
         break;
      if (ANativeWindow_setBuffersGeometry(app->window,0,0,WINDOW_FORMAT_RGBA_8888)) {
         finish(app,"geometry");
         break;
      }
      p->scene = rose_open(app->window,p->directory);
      if (!p->scene) {
         finish(app,rose_error());
         break;
      }
      REPORT("stage=surface renderer=zink_GM9446 size=%dx%d depth=%d triangles=%d",
             rose_width(p->scene),rose_height(p->scene),rose_depth(p->scene),rose_triangles(p->scene));
      p->clock = (struct rose_clock){0};
      break;
   case APP_CMD_TERM_WINDOW:
      release(app);
      break;
   case APP_CMD_GAINED_FOCUS:
      p->focused = 1;
      break;
   case APP_CMD_LOST_FOCUS:
      p->focused = 0;
      break;
   case APP_CMD_RESUME:
      p->active = 1;
      p->clock.next = 0;
      break;
   case APP_CMD_PAUSE:
      p->active = 0;
      break;
   default:
      break;
   }
   update_screen(app);
}

int
rose_native_directory(char *directory, size_t capacity)
{
   Dl_info info;
   if (!dladdr((void *)ANativeActivity_onCreate,&info) || !info.dli_fname ||
       !directory || info.dli_fname[0] != '/' || strlen(info.dli_fname) >= capacity)
      return 0;
   strcpy(directory,info.dli_fname);
   char *end = strrchr(directory,'/');
   if (!end || strcmp(end,"/librose_panel.so") || strchr(directory,'!'))
      return 0;
   *end = 0;
   return 1;
}

void
android_main(struct android_app *app)
{
   struct panel panel = {0};
   app->userData = &panel;
   app->onAppCmd = command;
   if (!rose_native_directory(panel.directory,sizeof(panel.directory)))
      finish(app,"native_library_directory");
   while (!app->destroyRequested) {
      int delay = -1;
      if (panel.scene && panel.active && panel.focused && !panel.done) {
         uint64_t now = clock_ns();
         if (!now) {
            finish(app,"clock");
            continue;
         }
         if (!panel.start)
            panel.start = now;
         uint64_t elapsed = now - panel.start;
         if (elapsed >= DEMO_SECONDS*UINT64_C(1000000000)) {
            finish(app,"timer");
            continue;
         }
         if (now >= panel.clock.next) {
            uint64_t started = now;
            if (!rose_present(panel.scene,rose_time(&panel.clock,now))) {
               finish(app,rose_error());
               continue;
            }
            if (++panel.frames == 1)
               REPORT("stage=first_swap ok=1");
            now = clock_ns();
            if (!rose_advance(&panel.clock,started,now)) {
               finish(app,"clock");
               continue;
            }
         }
         uint64_t next = panel.clock.next;
         delay = next > now ? (int)((next-now+999999)/1000000) : 0;
      }
      struct android_poll_source *source = NULL;
      int result = ALooper_pollOnce(delay,NULL,NULL,(void **)&source);
      if (result == ALOOPER_POLL_ERROR) {
         finish(app,"looper");
         break;
      }
      if (source)
         source->process(app,source);
   }
   release(app);
   update_screen(app);
   app->onAppCmd = NULL;
   app->userData = NULL;
}
