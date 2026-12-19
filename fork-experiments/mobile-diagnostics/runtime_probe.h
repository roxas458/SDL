/* AI-assisted fork-only experiment; zlib license. */
#ifndef RUNTIME_PROBE_H
#define RUNTIME_PROBE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#define PROBE_MEMORY_SAMPLES 8
#define PROBE_FRAME_BINS 251

typedef struct {
    uint64_t count, sum_ns, max_ns, slow_60, slow_30, slow_20;
    uint64_t bins[PROBE_FRAME_BINS];
} ProbeIntervals;

typedef struct {
    long rss_kib, peak_rss_kib, allocations;
    long samples[PROBE_MEMORY_SAMPLES];
    unsigned next, count;
} ProbeMemory;

typedef struct {
    uint64_t created, destroyed, live, peak_live, logical_bytes, peak_bytes, failures;
} ProbeResources;

typedef struct {
    ProbeMemory memory;
    ProbeResources textures;
    ProbeIntervals intervals;
    uint64_t frames, elapsed_ns, draw_ns, present_ns, present_max_ns;
    uint64_t input_events, input_frames, touch_overflow, touch_active;
    uint64_t input_queue_ns, input_queue_max_ns, input_present_ns, input_present_max_ns;
    uint64_t background_count, foreground_count, low_memory_count;
    uint64_t reset_count, recovery_ok, recovery_failed, device_lost, render_errors;
    uint64_t churn_ok, churn_failed;
    int backend; /* 1 GLES, 2 Vulkan; no raw handles exported. */
    int width, height, vsync, texture_formats, gl_major, gl_minor;
    long long max_texture, swapchain_images, graphics_queue, present_queue;
    bool gl_context_current, stress_enabled;
    int exit_code; /* -1 until exit */
} ProbeRuntime;

void probe_runtime_init(ProbeRuntime *p);
void probe_interval_add(ProbeIntervals *p, uint64_t ns);
int probe_percentile_ms(const ProbeIntervals *p, unsigned percent);
void probe_memory_sample(ProbeMemory *m, long rss, long hwm, long allocations);
void probe_memory_read(ProbeMemory *m, long allocations);
long probe_memory_growth(const ProbeMemory *m);
bool probe_memory_growth_warning(const ProbeMemory *m);
void probe_texture_created(ProbeResources *r, uint64_t bytes);
void probe_texture_destroyed(ProbeResources *r, uint64_t bytes);
void probe_runtime_json(FILE *f, const ProbeRuntime *p);
#endif
