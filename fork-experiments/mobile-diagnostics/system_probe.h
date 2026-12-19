/* AI-assisted fork-only experiment; zlib license. Not for upstream submission. */
#ifndef SYSTEM_PROBE_H
#define SYSTEM_PROBE_H
#include <SDL3/SDL.h>
#include "runtime_probe.h"
void system_probe_init(ProbeRuntime *runtime);
void system_probe_event(const SDL_Event *event);
void system_probe_tick(void);
void system_probe_background(bool paused);
void system_probe_graphics(unsigned frames, unsigned fps_milli, long rss_kib);
void system_probe_quit(void);
#endif
