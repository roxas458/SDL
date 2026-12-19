/* AI-assisted fork-only experiment; zlib license. */
#include "runtime_probe.h"
#include <inttypes.h>
#include <string.h>

void probe_runtime_init(ProbeRuntime *p)
{
    memset(p, 0, sizeof(*p));
    p->memory.rss_kib = p->memory.peak_rss_kib = p->memory.allocations = -1;
    p->vsync = -2;
    p->texture_formats = p->gl_major = p->gl_minor = -1;
    p->max_texture = p->swapchain_images = p->graphics_queue = p->present_queue = -1;
    p->stress_enabled = true;
    p->exit_code = -1;
}

void probe_interval_add(ProbeIntervals *p, uint64_t ns)
{
    uint64_t bin = ns / 1000000 + (ns % 1000000 != 0);
    if (bin >= PROBE_FRAME_BINS) bin = PROBE_FRAME_BINS - 1;
    ++p->bins[bin];
    ++p->count;
    p->sum_ns += ns;
    if (ns > p->max_ns) p->max_ns = ns;
    if (ns > 16666667) ++p->slow_60;
    if (ns > 33333333) ++p->slow_30;
    if (ns > 50000000) ++p->slow_20;
}

int probe_percentile_ms(const ProbeIntervals *p, unsigned percent)
{
    if (!p->count || percent < 1 || percent > 100) return -1;
    uint64_t rank = (p->count / 100) * percent +
        ((p->count % 100) * percent + 99) / 100;
    uint64_t seen = 0;
    for (int i = 0; i < PROBE_FRAME_BINS; ++i) {
        seen += p->bins[i];
        if (seen >= rank) return i; /* 250 is the saturated >249 ms bucket. */
    }
    return -1;
}

void probe_memory_sample(ProbeMemory *m, long rss, long hwm, long allocations)
{
    m->rss_kib = rss;
    m->peak_rss_kib = hwm;
    m->allocations = allocations;
    if (rss < 0) { m->next = m->count = 0; return; }
    m->samples[m->next] = rss;
    m->next = (m->next + 1) % PROBE_MEMORY_SAMPLES;
    if (m->count < PROBE_MEMORY_SAMPLES) ++m->count;
}

void probe_memory_read(ProbeMemory *m, long allocations)
{
    long rss = -1, hwm = -1;
    FILE *f = fopen("/proc/self/status", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            long value;
            if (sscanf(line, "VmRSS: %ld kB", &value) == 1) rss = value;
            if (sscanf(line, "VmHWM: %ld kB", &value) == 1) hwm = value;
        }
        fclose(f);
    }
    probe_memory_sample(m, rss, hwm, allocations);
}

long probe_memory_growth(const ProbeMemory *m)
{
    if (m->count < 2) return -1;
    unsigned first = (m->next + PROBE_MEMORY_SAMPLES - m->count) % PROBE_MEMORY_SAMPLES;
    unsigned last = (m->next + PROBE_MEMORY_SAMPLES - 1) % PROBE_MEMORY_SAMPLES;
    return m->samples[last] - m->samples[first];
}

bool probe_memory_growth_warning(const ProbeMemory *m)
{
    /* A monotonic, >= 8 MiB rise across eight consecutive samples warrants
       investigation, but does not prove a leak (drivers and caches grow). */
    if (m->count != PROBE_MEMORY_SAMPLES || probe_memory_growth(m) < 8192) return false;
    for (unsigned i = 1; i < m->count; ++i) {
        if (m->samples[(m->next+i)%PROBE_MEMORY_SAMPLES] <
            m->samples[(m->next+i-1)%PROBE_MEMORY_SAMPLES]) return false;
    }
    return true;
}

void probe_texture_created(ProbeResources *r, uint64_t bytes)
{
    ++r->created;
    ++r->live;
    r->logical_bytes += bytes;
    if (r->live > r->peak_live) r->peak_live = r->live;
    if (r->logical_bytes > r->peak_bytes) r->peak_bytes = r->logical_bytes;
}

void probe_texture_destroyed(ProbeResources *r, uint64_t bytes)
{
    if (!r->live || bytes > r->logical_bytes) { ++r->failures; return; }
    ++r->destroyed;
    --r->live;
    r->logical_bytes -= bytes;
}

static int64_t avg_us(uint64_t ns, uint64_t count)
{
    return count ? (int64_t)(ns / count / 1000) : -1;
}

void probe_runtime_json(FILE *f, const ProbeRuntime *p)
{
    const ProbeIntervals *i = &p->intervals;
    const ProbeResources *r = &p->textures;
    const ProbeMemory *m = &p->memory;
    fprintf(f, "{\"backend\":\"%s\",\"exit_code\":%d,\"frames\":%" PRIu64
            ",\"sample_ms\":%" PRIu64 ",\"fps_milli\":%" PRIu64
            ",\"interval_mean_us\":%" PRId64 ",\"interval_max_us\":%" PRIu64
            ",\"p50_ms_bucket\":%d,\"p95_ms_bucket\":%d,\"p99_ms_bucket\":%d"
            ",\"over_16_67ms\":%" PRIu64 ",\"over_33_33ms\":%" PRIu64 ",\"over_50ms\":%" PRIu64
            ",\"draw_mean_us\":%" PRId64 ",\"present_mean_us\":%" PRId64 ",\"present_max_us\":%" PRIu64,
            p->backend == 2 ? "vulkan" : p->backend == 1 ? "opengles2" : "unknown",
            p->exit_code, p->frames, p->elapsed_ns / 1000000,
            p->elapsed_ns ? (uint64_t)((double)p->frames * 1000000000000.0 / p->elapsed_ns) : 0,
            avg_us(i->sum_ns, i->count), i->max_ns / 1000,
            probe_percentile_ms(i, 50), probe_percentile_ms(i, 95), probe_percentile_ms(i, 99),
            i->slow_60, i->slow_30, i->slow_20,
            avg_us(p->draw_ns, p->frames),
            avg_us(p->present_ns, p->frames), p->present_max_ns / 1000);
    fprintf(f, ",\"capabilities\":{\"width\":%d,\"height\":%d,\"vsync\":%d,\"max_texture\":%lld,"
            "\"texture_formats\":%d,\"swapchain_images\":%lld,\"graphics_queue_family\":%lld,"
            "\"present_queue_family\":%lld,\"gl_context_current\":%s,\"gl_major\":%d,\"gl_minor\":%d}",
            p->width,p->height,p->vsync,p->max_texture,p->texture_formats,p->swapchain_images,
            p->graphics_queue,p->present_queue,p->gl_context_current ? "true" : "false",p->gl_major,p->gl_minor);
    fprintf(f, ",\"touch\":{\"events\":%" PRIu64 ",\"sampled_frames\":%" PRIu64
            ",\"overflow\":%" PRIu64 ",\"active\":%" PRIu64
            ",\"queue_mean_us\":%" PRId64 ",\"queue_max_us\":%" PRIu64
            ",\"event_to_present_return_mean_us\":%" PRId64 ",\"event_to_present_return_max_us\":%" PRIu64 "}",
            p->input_events,p->input_frames,p->touch_overflow,p->touch_active,
            avg_us(p->input_queue_ns,p->input_events),p->input_queue_max_ns/1000,
            avg_us(p->input_present_ns,p->input_frames),p->input_present_max_ns/1000);
    fprintf(f, ",\"memory\":{\"rss_kib\":%ld,\"peak_rss_kib\":%ld,\"sdl_allocations\":%ld,"
            "\"growth_kib\":%ld,\"sample_count\":%u,\"growth_warning\":%s}",
            m->rss_kib,m->peak_rss_kib,m->allocations,probe_memory_growth(m),m->count,
            probe_memory_growth_warning(m) ? "true" : "false");
    fprintf(f, ",\"textures\":{\"created\":%" PRIu64 ",\"destroyed\":%" PRIu64 ",\"live\":%" PRIu64
            ",\"peak_live\":%" PRIu64 ",\"logical_bytes\":%" PRIu64 ",\"peak_logical_bytes\":%" PRIu64
            ",\"failures\":%" PRIu64 ",\"stress_enabled\":%s,\"churn_ok\":%" PRIu64 ",\"churn_failed\":%" PRIu64 "}",
            r->created,r->destroyed,r->live,r->peak_live,r->logical_bytes,r->peak_bytes,r->failures,
            p->stress_enabled ? "true" : "false",p->churn_ok,p->churn_failed);
    fprintf(f, ",\"lifecycle\":{\"background\":%" PRIu64 ",\"foreground\":%" PRIu64
            ",\"low_memory\":%" PRIu64 ",\"reset\":%" PRIu64 ",\"recovery_ok\":%" PRIu64
            ",\"recovery_failed\":%" PRIu64 ",\"device_lost\":%" PRIu64 ",\"render_errors\":%" PRIu64 "}}",
            p->background_count,p->foreground_count,p->low_memory_count,p->reset_count,p->recovery_ok,
            p->recovery_failed,p->device_lost,p->render_errors);
}
