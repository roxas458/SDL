/* AI-assisted fork-only experiment; zlib license. */
#include "../runtime_probe.h"
#include <assert.h>

int main(void)
{
    ProbeRuntime p;
    probe_runtime_init(&p);
    assert(p.exit_code == -1 && p.memory.rss_kib == -1);
    assert(probe_percentile_ms(&p.intervals, 95) == -1);
    assert(probe_memory_growth(&p.memory) == -1);

    for (int i = 0; i < 95; ++i) probe_interval_add(&p.intervals, 16000000);
    for (int i = 0; i < 4; ++i) probe_interval_add(&p.intervals, 45000000);
    probe_interval_add(&p.intervals, 1000000000);
    assert(p.intervals.count == 100);
    assert(probe_percentile_ms(&p.intervals, 50) == 16);
    assert(probe_percentile_ms(&p.intervals, 95) == 16);
    assert(probe_percentile_ms(&p.intervals, 99) == 45);
    assert(probe_percentile_ms(&p.intervals, 100) == 250);
    assert(probe_percentile_ms(&p.intervals, 0) == -1);
    assert(probe_percentile_ms(&p.intervals, 101) == -1);
    assert(p.intervals.slow_60 == 5 && p.intervals.slow_30 == 5 && p.intervals.slow_20 == 1);

    for (int i = 0; i < 8; ++i) probe_memory_sample(&p.memory, 10000 + i * 1200, 30000, 50);
    assert(probe_memory_growth(&p.memory) == 8400);
    assert(probe_memory_growth_warning(&p.memory));
    probe_memory_sample(&p.memory, 13000, 30000, 50);
    assert(!probe_memory_growth_warning(&p.memory));
    probe_memory_sample(&p.memory, -1, -1, -1);
    assert(p.memory.count == 0 && !probe_memory_growth_warning(&p.memory));
    for (int i = 0; i < 20; ++i) probe_memory_sample(&p.memory, 20000, 30000, 50);
    assert(p.memory.count == 8 && probe_memory_growth(&p.memory) == 0);
    assert(!probe_memory_growth_warning(&p.memory));

    probe_texture_created(&p.textures, 262144);
    for (int i = 0; i < 10000; ++i) {
        probe_texture_created(&p.textures, 262144);
        probe_texture_destroyed(&p.textures, 262144);
        assert(p.textures.live == 1);
    }
    probe_texture_destroyed(&p.textures, 262144);
    assert(p.textures.live == 0 && p.textures.logical_bytes == 0);
    assert(p.textures.created == p.textures.destroyed && p.textures.peak_live == 2);
    assert(p.textures.peak_bytes == 524288);
    probe_texture_destroyed(&p.textures, 262144);
    assert(p.textures.failures == 1 && p.textures.live == 0);

    p.backend = 2;
    p.frames = 100;
    p.elapsed_ns = 2000000000;
    p.draw_ns = 10000000;
    p.present_ns = 100000000;
    p.present_max_ns = 4000000;
    p.exit_code = 0;
    probe_runtime_json(stdout, &p);
    puts("");
    return 0;
}
