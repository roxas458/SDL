/* AI-assisted, independent fork experiment. Not for upstream submission.
 * Distributed under the zlib license in ../../LICENSE.txt. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include "system_probe.h"
#include "runtime_probe.h"

#if defined(SDL_PLATFORM_ANDROID) && !defined(__aarch64__)
#error This experimental APK targets Android ARM64 only
#endif

static ProbeRuntime runtime;
static uint64_t texture_bytes;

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

/* Replacement is bounded: at most two probe-owned RGBA textures, each
 * 256x256 or smaller. Logical bytes exclude driver alignment and staging. */
static SDL_Texture *make_texture(SDL_Renderer *renderer, uint64_t *bytes)
{
    static Uint8 pixels[256 * 256 * 4];
    int side = runtime.stress_enabled ? 256 : 2;
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            Uint8 *p = &pixels[(y * side + x) * 4];
            bool light = ((x / (side / 2)) ^ (y / (side / 2))) != 0;
            p[0] = light ? 255 : 40;
            p[1] = light ? 255 : 200;
            p[2] = light ? 255 : 80;
            p[3] = 255;
        }
    }
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_STATIC, side, side);
    if (!t) { ++runtime.textures.failures; return NULL; }
    uint64_t size = (uint64_t)side * side * 4;
    probe_texture_created(&runtime.textures, size);
    if (!SDL_UpdateTexture(t, NULL, pixels, side * 4)) {
        SDL_DestroyTexture(t);
        probe_texture_destroyed(&runtime.textures, size);
        ++runtime.textures.failures;
        return NULL;
    }
    *bytes = size;
    return t;
}

static void release_texture(SDL_Texture **texture)
{
    if (!*texture) return;
    SDL_DestroyTexture(*texture);
    probe_texture_destroyed(&runtime.textures, texture_bytes);
    *texture = NULL;
    texture_bytes = 0;
}

static void capabilities(SDL_Window *window, SDL_Renderer *renderer)
{
    SDL_PropertiesID props = SDL_GetRendererProperties(renderer);
    runtime.max_texture = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, -1);
    runtime.swapchain_images = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_VULKAN_SWAPCHAIN_IMAGE_COUNT_NUMBER, -1);
    runtime.graphics_queue = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_VULKAN_GRAPHICS_QUEUE_FAMILY_INDEX_NUMBER, -1);
    runtime.present_queue = SDL_GetNumberProperty(props, SDL_PROP_RENDERER_VULKAN_PRESENT_QUEUE_FAMILY_INDEX_NUMBER, -1);
    const SDL_PixelFormat *formats = SDL_GetPointerProperty(props, SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, NULL);
    runtime.texture_formats = -1;
    if (formats) {
        runtime.texture_formats = 0;
        while (*formats++ != SDL_PIXELFORMAT_UNKNOWN) ++runtime.texture_formats;
    }
    if (!SDL_GetRenderVSync(renderer, &runtime.vsync)) runtime.vsync = -2;
    runtime.gl_context_current = runtime.backend == 1 &&
        SDL_GL_GetCurrentContext() && SDL_GL_GetCurrentWindow() == window;
    runtime.gl_major = runtime.gl_minor = -1;
    if (runtime.gl_context_current) {
        if (!SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &runtime.gl_major)) runtime.gl_major = -1;
        if (!SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &runtime.gl_minor)) runtime.gl_minor = -1;
    }
}

static void report(SDL_Window *window, SDL_Renderer *renderer)
{
    int w, h, pw, ph, rw, rh;
    capabilities(window, renderer);
    SDL_Log("renderer=%s video=%s scale=%.2f density=%.2f",
            SDL_GetRendererName(renderer), SDL_GetCurrentVideoDriver(),
            (double)SDL_GetWindowDisplayScale(window),
            (double)SDL_GetWindowPixelDensity(window));
    if (SDL_GetWindowSize(window, &w, &h) &&
        SDL_GetWindowSizeInPixels(window, &pw, &ph) &&
        SDL_GetRenderOutputSize(renderer, &rw, &rh)) {
        runtime.width = rw; runtime.height = rh;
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
    Uint64 latest_input, draw_sum, present_sum, present_max;
    ProbeIntervals pacing;
    unsigned frames, intervals, input_events, input_frames, overflow;
} Metrics;

static void clear_metrics(Metrics *m)
{
    SDL_zero(*m);
    m->start = SDL_GetTicksNS();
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

static void record_frame(Metrics *m, Uint64 begin, Uint64 submit, Uint64 end)
{
    if (m->last_present) {
        Uint64 interval = end - m->last_present;
        probe_interval_add(&m->pacing, interval);
        m->interval_sum += interval;
        if (interval > m->interval_max) m->interval_max = interval;
        ++m->intervals;
    }
    m->last_present = end;
    m->render_sum += end - begin;
    m->draw_sum += submit - begin;
    m->present_sum += end - submit;
    if (end - submit > m->present_max) m->present_max = end - submit;
    ++m->frames;
    if (m->latest_input && end >= m->latest_input) {
        Uint64 latency = end - m->latest_input;
        m->input_present_sum += latency;
        if (latency > m->input_present_max) m->input_present_max = latency;
        ++m->input_frames;
        m->latest_input = 0;
    }
}

static void report_metrics(Metrics *m, const Contact *contacts, bool final)
{
    Uint64 elapsed = SDL_GetTicksNS() - m->start;
    if ((!final && elapsed < REPORT_NS) || !elapsed || !m->frames) return;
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
    if (!final) probe_memory_read(&runtime.memory, SDL_GetNumAllocations());
    runtime.frames = m->frames;
    runtime.elapsed_ns = elapsed;
    runtime.intervals = m->pacing;
    runtime.draw_ns = m->draw_sum;
    runtime.present_ns = m->present_sum;
    runtime.present_max_ns = m->present_max;
    runtime.input_events = m->input_events;
    runtime.input_frames = m->input_frames;
    runtime.touch_overflow = m->overflow;
    runtime.touch_active = active;
    runtime.input_queue_ns = m->queue_sum;
    runtime.input_queue_max_ns = m->queue_max;
    runtime.input_present_ns = m->input_present_sum;
    runtime.input_present_max_ns = m->input_present_max;
    SDL_Log("memory rss_kib=%ld hwm_kib=%ld sdl_allocations=%ld growth_warning=%d",
            runtime.memory.rss_kib, runtime.memory.peak_rss_kib,
            runtime.memory.allocations, probe_memory_growth_warning(&runtime.memory));
    SDL_Log("frame p95_bucket_ms=%d p99_bucket_ms=%d texture_live=%llu logical_bytes=%llu",
            probe_percentile_ms(&m->pacing, 95), probe_percentile_ms(&m->pacing, 99),
            (unsigned long long)runtime.textures.live, (unsigned long long)runtime.textures.logical_bytes);
    system_probe_graphics(m->frames, (unsigned)((double)m->frames * 1000000000000.0 / (double)elapsed), runtime.memory.rss_kib);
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
    return true;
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
    Uint64 last_churn = 0;
    (void)argc; (void)argv;
    probe_runtime_init(&runtime);
    runtime.backend = SDL_strcmp(PROBE_RENDERER, "vulkan") == 0 ? 2 : 1;

    if (!SDL_Init(SDL_INIT_VIDEO)) goto failure;
    if (!SDL_AddEventWatch(lifecycle, NULL)) goto failure;
    watch = true;
    SDL_Log("requested renderer: %s", PROBE_RENDERER);
    for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
        SDL_Log("compiled renderer: %s", SDL_GetRenderDriver(i));

    window = SDL_CreateWindow("SDL Android probe 0.5.0", 640, 480,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) goto failure;
    renderer = SDL_CreateRenderer(window, PROBE_RENDERER);
    if (!renderer) goto failure;
    if (SDL_strcmp(SDL_GetRendererName(renderer), PROBE_RENDERER) != 0) {
        SDL_SetError("unexpected renderer backend");
        goto failure;
    }
    SDL_Log("vsync request=off result=%s", SDL_SetRenderVSync(renderer, 0) ? "ok" : "unsupported");
    texture = make_texture(renderer, &texture_bytes);
    if (!texture) goto failure;
    report(window, renderer);
    system_probe_init(&runtime);
    system_started = true;
    probe_memory_read(&runtime.memory, SDL_GetNumAllocations());
    clear_metrics(&metrics);
    last_churn = SDL_GetTicksNS();

    while (running) {
        while (SDL_PollEvent(&event)) {
            if (SDL_GetAtomicInt(&background)) system_probe_background(true);
            system_probe_event(&event);
            switch (event.type) {
            case SDL_EVENT_TERMINATING:
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
            case SDL_EVENT_WILL_ENTER_BACKGROUND:
                ++runtime.background_count;
                system_probe_background(true);
                SDL_zeroa(contacts);
                was_background = true;
                break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
                ++runtime.foreground_count;
                if (!SDL_GetAtomicInt(&background)) system_probe_background(false);
                SDL_zeroa(contacts);
                was_background = true;
                break;
            case SDL_EVENT_LOW_MEMORY:
                ++runtime.low_memory_count;
                runtime.stress_enabled = false;
                runtime.memory.count = runtime.memory.next = 0;
                reset = true; /* Replace the texture with the tiny variant. */
                break;
            case SDL_EVENT_DID_ENTER_BACKGROUND:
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
                ++runtime.reset_count;
                reset = true; break;
            case SDL_EVENT_RENDER_DEVICE_LOST:
                ++runtime.device_lost;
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
            runtime.memory.count = runtime.memory.next = 0;
            last_churn = SDL_GetTicksNS();
            clear_metrics(&metrics);
            render_failures = 0;
            report(window, renderer);
        }
        if (reset) {
            release_texture(&texture);
            texture = make_texture(renderer, &texture_bytes);
            if (!texture) {
                SDL_Log("texture recovery failed: %s", SDL_GetError());
                ++runtime.recovery_failed;
                if (++recovery_failures >= 3) goto failure;
                system_probe_tick();
                SDL_Delay(100);
                continue;
            }
            ++runtime.recovery_ok;
            reset = false;
            recovery_failures = 0;
            render_failures = 0;
            clear_metrics(&metrics);
            last_churn = SDL_GetTicksNS();
            SDL_Log("diagnostic texture recreated");
        }
        int w, h;
        if (!SDL_GetRenderOutputSize(renderer, &w, &h)) {
            ++runtime.render_errors;
            if (!SDL_GetAtomicInt(&background) && ++render_failures >= 3) goto failure;
            system_probe_tick();
            SDL_Delay(100);
            continue;
        }
        if (w <= 0 || h <= 0) { clear_metrics(&metrics); system_probe_tick(); SDL_Delay(50); continue; }
        Uint64 begin = SDL_GetTicksNS();
        runtime.width = w; runtime.height = h;
        bool drawn = draw_frame(renderer, texture, contacts, w, h);
        Uint64 submitted = SDL_GetTicksNS();
        if (!drawn || !SDL_RenderPresent(renderer)) {
            ++runtime.render_errors;
            SDL_Log("render failed: %s", SDL_GetError());
            if (!SDL_GetAtomicInt(&background) && ++render_failures >= 3) goto failure;
            system_probe_tick();
            SDL_Delay(100);
            continue; /* Pump pending lifecycle or reset events before retrying. */
        }
        render_failures = 0;
        Uint64 end = SDL_GetTicksNS();
        record_frame(&metrics, begin, submitted, end);
        if (!SDL_GetAtomicInt(&background) && runtime.stress_enabled &&
            end - last_churn >= 5000000000ULL) {
            last_churn = end;
            uint64_t replacement_bytes = 0;
            SDL_Texture *replacement = make_texture(renderer, &replacement_bytes);
            if (replacement) {
                release_texture(&texture);
                texture = replacement;
                texture_bytes = replacement_bytes;
                ++runtime.churn_ok;
            } else {
                ++runtime.churn_failed; /* Original texture is still usable. */
            }
        }
        if (!SDL_GetAtomicInt(&background)) {
            if (SDL_GetTicksNS() - metrics.start >= REPORT_NS)
                capabilities(window, renderer);
            report_metrics(&metrics, contacts, false);
            system_probe_tick();
        }
        SDL_Delay(1); /* Explicit pacing; not an unrestricted GPU benchmark. */
    }
    status = 0;
    goto cleanup;
failure:
    SDL_Log("probe failed: %s", SDL_GetError());
cleanup:
    runtime.exit_code = status;
    if (watch) SDL_RemoveEventWatch(lifecycle, NULL);
    release_texture(&texture);
    if (system_started) {
        if (!was_background && !SDL_GetAtomicInt(&background))
            report_metrics(&metrics, contacts, true);
        system_probe_quit();
    }
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
