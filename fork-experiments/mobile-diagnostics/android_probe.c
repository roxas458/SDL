/* AI-assisted, independent fork experiment. Not for upstream submission.
 * Distributed under the zlib license in ../../LICENSE.txt. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include "system_probe.h"

#ifndef PROBE_RENDERER
#define PROBE_RENDERER "opengles2"
#endif

static SDL_AtomicInt background;

static bool SDLCALL lifecycle(void *unused, SDL_Event *event)
{
    (void)unused;
    switch (event->type) {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        SDL_SetAtomicInt(&background, 1);
        SDL_Log("lifecycle: will enter background");
        break;
    case SDL_EVENT_DID_ENTER_BACKGROUND:
        SDL_Log("lifecycle: did enter background");
        break;
    case SDL_EVENT_WILL_ENTER_FOREGROUND:
        SDL_Log("lifecycle: will enter foreground");
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        SDL_SetAtomicInt(&background, 0);
        SDL_Log("lifecycle: did enter foreground");
        break;
    case SDL_EVENT_LOW_MEMORY: SDL_Log("lifecycle: low memory"); break;
    case SDL_EVENT_TERMINATING: SDL_Log("lifecycle: terminating"); break;
    default: break;
    }
    return true;
}

static SDL_Texture *make_texture(SDL_Renderer *renderer)
{
    static const Uint8 pixels[16] = {
        255, 255, 255, 255, 40, 200, 80, 255,
        40, 200, 80, 255, 255, 255, 255, 255
    };
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_STATIC, 2, 2);
    if (t && !SDL_UpdateTexture(t, NULL, pixels, 8)) {
        SDL_DestroyTexture(t);
        return NULL;
    }
    return t;
}

static void report(SDL_Window *window, SDL_Renderer *renderer)
{
    int w, h, pw, ph, rw, rh;
    SDL_Log("renderer=%s video=%s scale=%.2f density=%.2f",
            SDL_GetRendererName(renderer), SDL_GetCurrentVideoDriver(),
            (double)SDL_GetWindowDisplayScale(window),
            (double)SDL_GetWindowPixelDensity(window));
    if (SDL_GetWindowSize(window, &w, &h) &&
        SDL_GetWindowSizeInPixels(window, &pw, &ph) &&
        SDL_GetRenderOutputSize(renderer, &rw, &rh)) {
        SDL_Log("logical=%dx%d pixels=%dx%d output=%dx%d", w,h,pw,ph,rw,rh);
    } else {
        SDL_Log("dimension query failed: %s", SDL_GetError());
    }
}

#define MAX_CONTACTS 16
#define REPORT_NS 2000000000ULL

typedef struct {
    bool active;
    SDL_TouchID device;
    SDL_FingerID id;
    float x, y;
} Contact;

typedef struct {
    Uint64 start, last_present, interval_sum, interval_max, render_sum;
    Uint64 queue_sum, queue_max, input_present_sum, input_present_max;
    Uint64 latest_input;
    unsigned frames, intervals, input_events, input_frames, overflow;
} Metrics;

static void clear_metrics(Metrics *m)
{
    SDL_zero(*m);
    m->start = SDL_GetTicksNS();
}

static long rss_kib(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[256];
    long rss = -1;
    if (!f) return -1;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "VmRSS: %ld kB", &rss) == 1) break;
    }
    fclose(f);
    return rss;
}

static double milliseconds(Uint64 ns)
{
    return (double)ns / 1000000.0;
}

static void record_input(Metrics *m, Uint64 timestamp)
{
    Uint64 now = SDL_GetTicksNS();
    if (!timestamp || timestamp > now) return;
    Uint64 latency = now - timestamp;
    m->queue_sum += latency;
    if (latency > m->queue_max) m->queue_max = latency;
    ++m->input_events;
    if (timestamp > m->latest_input) m->latest_input = timestamp;
}

static void handle_touch(Contact *contacts, Metrics *m, const SDL_TouchFingerEvent *e)
{
    int slot = -1, free_slot = -1;
    record_input(m, e->timestamp);
    for (int i = 0; i < MAX_CONTACTS; ++i) {
        if (contacts[i].active && contacts[i].device == e->touchID &&
            contacts[i].id == e->fingerID) slot = i;
        if (!contacts[i].active && free_slot < 0) free_slot = i;
    }
    if (e->type == SDL_EVENT_FINGER_DOWN && slot < 0) {
        slot = free_slot;
        if (slot < 0) { ++m->overflow; return; }
        contacts[slot].active = true;
        contacts[slot].device = e->touchID;
        contacts[slot].id = e->fingerID;
    }
    if (slot < 0) return; /* Never resurrect canceled or unknown contacts. */
    contacts[slot].x = SDL_clamp(e->x, 0.0f, 1.0f);
    contacts[slot].y = SDL_clamp(e->y, 0.0f, 1.0f);
    if (e->type == SDL_EVENT_FINGER_UP || e->type == SDL_EVENT_FINGER_CANCELED)
        contacts[slot].active = false;
}

static void record_frame(Metrics *m, Uint64 begin, Uint64 end)
{
    if (m->last_present) {
        Uint64 interval = end - m->last_present;
        m->interval_sum += interval;
        if (interval > m->interval_max) m->interval_max = interval;
        ++m->intervals;
    }
    m->last_present = end;
    m->render_sum += end - begin;
    ++m->frames;
    if (m->latest_input && end >= m->latest_input) {
        Uint64 latency = end - m->latest_input;
        m->input_present_sum += latency;
        if (latency > m->input_present_max) m->input_present_max = latency;
        ++m->input_frames;
        m->latest_input = 0;
    }
}

static void report_metrics(Metrics *m, const Contact *contacts)
{
    Uint64 elapsed = SDL_GetTicksNS() - m->start;
    if (elapsed < REPORT_NS) return;
    unsigned active = 0;
    for (int i = 0; i < MAX_CONTACTS; ++i) if (contacts[i].active) ++active;
    SDL_Log("perf renderer=%s frames=%u fps=%.2f interval_avg_ms=%.3f interval_max_ms=%.3f render_cpu_wall_avg_ms=%.3f",
            PROBE_RENDERER, m->frames, (double)m->frames * 1000000000.0 / (double)elapsed,
            m->intervals ? milliseconds(m->interval_sum) / m->intervals : 0.0,
            milliseconds(m->interval_max),
            m->frames ? milliseconds(m->render_sum) / m->frames : 0.0);
    SDL_Log("input events=%u sampled_frames=%u queue_avg_ms=%.3f queue_max_ms=%.3f latest_event_to_present_return_avg_ms=%.3f latest_event_to_present_return_max_ms=%.3f active=%u overflow=%u",
            m->input_events, m->input_frames,
            m->input_events ? milliseconds(m->queue_sum) / m->input_events : 0.0,
            milliseconds(m->queue_max),
            m->input_frames ? milliseconds(m->input_present_sum) / m->input_frames : 0.0,
            milliseconds(m->input_present_max), active, m->overflow);
    long rss = rss_kib();
    SDL_Log("memory process_rss_kib=%ld sdl_allocation_count=%d", rss, SDL_GetNumAllocations());
    system_probe_graphics(m->frames, (unsigned)((double)m->frames * 1000000000000.0 / (double)elapsed), rss);
    clear_metrics(m);
}

static bool draw_frame(SDL_Renderer *renderer, SDL_Texture *texture,
                       const Contact *contacts, int w, int h)
{
    SDL_FRect sample = {12, 12, 96, 96};
    if (!SDL_SetRenderDrawColor(renderer, 25, 45, 70, 255) ||
        !SDL_RenderClear(renderer) ||
        !SDL_RenderTexture(renderer, texture, NULL, &sample)) return false;
    for (int i = 0; i < MAX_CONTACTS; ++i) {
        if (!contacts[i].active) continue;
        SDL_FRect marker = {contacts[i].x * w - 24, contacts[i].y * h - 24, 48, 48};
        if (!SDL_SetRenderDrawColor(renderer, 255, (Uint8)(70 + i * 10), 60, 255) ||
            !SDL_RenderFillRect(renderer, &marker)) return false;
    }
    return SDL_RenderPresent(renderer);
}

int main(int argc, char **argv)
{
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    SDL_Event event;
    Contact contacts[MAX_CONTACTS] = {0};
    Metrics metrics;
    bool system_started = false, watch = false, running = true, reset = false, was_background = false;
    unsigned recovery_failures = 0, render_failures = 0;
    int status = 1;
    (void)argc; (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO)) goto failure;
    if (!SDL_AddEventWatch(lifecycle, NULL)) goto failure;
    watch = true;
    SDL_Log("requested renderer: %s", PROBE_RENDERER);
    for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
        SDL_Log("compiled renderer: %s", SDL_GetRenderDriver(i));

    window = SDL_CreateWindow("SDL Android probe 0.4.0", 640, 480,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) goto failure;
    renderer = SDL_CreateRenderer(window, PROBE_RENDERER);
    if (!renderer) goto failure;
    SDL_Log("vsync request=off result=%s", SDL_SetRenderVSync(renderer, 0) ? "ok" : "unsupported");
    texture = make_texture(renderer);
    if (!texture) goto failure;
    report(window, renderer);
    system_probe_init();
    system_started = true;
    clear_metrics(&metrics);

    while (running) {
        while (SDL_PollEvent(&event)) {
            system_probe_background(SDL_GetAtomicInt(&background) != 0);
            system_probe_event(&event);
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
            case SDL_EVENT_DID_ENTER_BACKGROUND:
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                SDL_zeroa(contacts);
                was_background = true;
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                if (!SDL_GetAtomicInt(&background)) report(window, renderer);
                break;
            case SDL_EVENT_RENDER_TARGETS_RESET:
            case SDL_EVENT_RENDER_DEVICE_RESET:
                SDL_Log("renderer reset event: %u", (unsigned)event.type);
                reset = true; break;
            case SDL_EVENT_RENDER_DEVICE_LOST:
                SDL_Log("renderer device lost (unrecoverable)");
                goto cleanup;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                if (!SDL_GetAtomicInt(&background))
                    handle_touch(contacts, &metrics, &event.tfinger);
                break;
            default: break;
            }
        }
        if (!running) break;
        system_probe_background(SDL_GetAtomicInt(&background) != 0);
        if (SDL_GetAtomicInt(&background)) {
            was_background = true;
            SDL_zeroa(contacts);
            SDL_Delay(50);
            continue;
        }
        if (was_background) {
            was_background = false;
            clear_metrics(&metrics);
            render_failures = 0;
            report(window, renderer);
        }
        if (reset) {
            if (texture) { SDL_DestroyTexture(texture); texture = NULL; }
            texture = make_texture(renderer);
            if (!texture) {
                SDL_Log("texture recovery failed: %s", SDL_GetError());
                if (++recovery_failures >= 3) goto failure;
                SDL_Delay(100);
                continue;
            }
            reset = false;
            recovery_failures = 0;
            render_failures = 0;
            clear_metrics(&metrics);
            SDL_Log("diagnostic texture recreated");
        }
        int w, h;
        if (!SDL_GetRenderOutputSize(renderer, &w, &h)) {
            if (SDL_GetAtomicInt(&background)) continue;
            goto failure;
        }
        if (w <= 0 || h <= 0) { clear_metrics(&metrics); SDL_Delay(50); continue; }
        Uint64 begin = SDL_GetTicksNS();
        if (!draw_frame(renderer, texture, contacts, w, h)) {
            SDL_Log("render failed: %s", SDL_GetError());
            if (!SDL_GetAtomicInt(&background) && ++render_failures >= 3) goto failure;
            SDL_Delay(100);
            continue; /* Pump pending lifecycle or reset events before retrying. */
        }
        render_failures = 0;
        record_frame(&metrics, begin, SDL_GetTicksNS());
        report_metrics(&metrics, contacts);
        system_probe_tick();
        SDL_Delay(1); /* Explicit pacing; not an unrestricted GPU benchmark. */
    }
    status = 0;
    goto cleanup;
failure:
    SDL_Log("probe failed: %s", SDL_GetError());
cleanup:
    if (system_started) system_probe_quit();
    if (watch) SDL_RemoveEventWatch(lifecycle, NULL);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
