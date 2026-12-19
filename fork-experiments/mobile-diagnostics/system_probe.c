/* AI-assisted fork-only experiment; zlib license in ../../LICENSE.txt.
 * No recording, network access or device identifiers in reports. */
#include "system_probe.h"
#include <stdio.h>

#define PAD_LIMIT 16
#define RATE 48000
#define TONE_FRAMES 5760
#define REPORT_NS 2000000000ULL

static SDL_AudioStream *audio;
static SDL_Gamepad *pads[PAD_LIMIT];
static bool audio_ready, gamepads_ready, paused;
static unsigned tone_count, audio_errors, rumble_ok, rumble_errors, axis_events, button_events;
static Sint64 enqueue_us = -1;
static Uint64 last_tone, last_report;
static unsigned graphics_frames, graphics_fps_milli;
static long graphics_rss = -1;
static char *report_path;
static char *temporary_path;
static ProbeRuntime *runtime;
static Uint64 last_audio_poll, pending_since, retry_at;
static unsigned queue_peak, drain_ok, drain_canceled, drain_stalled, queue_errors;
static unsigned audio_route_events, audio_open_ok, audio_open_failed, retries;
static Sint64 last_drain_us = -1;
static bool pending, reopen_requested;

#define AUDIO_POLL_NS 20000000ULL
#define AUDIO_STALL_NS 2000000000ULL
#define AUDIO_RETRY_NS 1000000000ULL
#define AUDIO_MAX_RETRIES 3

static void cancel_pending(void)
{
    if (pending) ++drain_canceled;
    pending = false;
}

static void close_audio(void)
{
    cancel_pending();
    if (audio) SDL_DestroyAudioStream(audio);
    audio = NULL;
}

static bool open_audio(void)
{
    SDL_AudioSpec input;
    SDL_zero(input);
    input.format = SDL_AUDIO_F32;
    input.channels = 1;
    input.freq = RATE;
    audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &input, NULL, NULL);
    if (audio && !SDL_ResumeAudioStreamDevice(audio)) close_audio();
    if (!audio) {
        ++audio_open_failed;
        SDL_Log("audio open failed: %s", SDL_GetError());
        return false;
    }
    ++audio_open_ok;
    return true;
}

/* SDL's default-output stream can migrate across playback devices. Do not
 * reopen merely on a route event; only retry an actual stream failure. */
static void request_reopen(void)
{
    close_audio();
    if (!reopen_requested) {
        retries = 0;
        reopen_requested = true;
        retry_at = SDL_GetTicksNS() + AUDIO_RETRY_NS;
    }
}


static int queued_bytes(void)
{
    return audio ? SDL_GetAudioStreamQueued(audio) : -1;
}

static void tone(void)
{
    float samples[TONE_FRAMES];
    Uint64 now = SDL_GetTicksNS();
    if (!audio || paused || (last_tone && now - last_tone < 500000000ULL)) return;
    int queue = queued_bytes();
    if (queue < 0) { ++queue_errors; request_reopen(); return; }
    if (pending || queue != 0) return; /* No accumulating audio on repeated input. */
    last_tone = now;
    for (int i = 0; i < TONE_FRAMES; ++i) {
        float envelope = SDL_min(1.0f, SDL_min(i / 480.0f, (TONE_FRAMES - 1 - i) / 480.0f));
        samples[i] = 0.06f * envelope * SDL_sinf(6.28318530718f * 440.0f * i / RATE);
    }
    Uint64 begin = SDL_GetTicksNS();
    if (SDL_PutAudioStreamData(audio, samples, sizeof(samples))) {
        enqueue_us = (Sint64)((SDL_GetTicksNS() - begin) / 1000);
        ++tone_count;
        pending = true;
        pending_since = SDL_GetTicksNS();
        if (sizeof(samples) > queue_peak) queue_peak = sizeof(samples);
        SDL_Log("audio tone queued, enqueue_us=%lld", (long long)enqueue_us);
    } else {
        ++audio_errors;
        SDL_Log("audio enqueue failed: %s", SDL_GetError());
        request_reopen();
    }
}

static int pad_slot(SDL_JoystickID id)
{
    for (int i = 0; i < PAD_LIMIT; ++i)
        if (pads[i] && SDL_GetGamepadID(pads[i]) == id) return i;
    return -1;
}

static void open_pad(SDL_JoystickID id)
{
    if (!gamepads_ready || pad_slot(id) >= 0) return;
    for (int i = 0; i < PAD_LIMIT; ++i) {
        if (pads[i]) continue;
        pads[i] = SDL_OpenGamepad(id);
        if (pads[i]) SDL_Log("gamepad connected slot=%d connection=%d", i,
                              (int)SDL_GetGamepadConnectionState(pads[i]));
        else SDL_Log("gamepad open failed: %s", SDL_GetError());
        return;
    }
    SDL_Log("gamepad limit reached");
}

static void close_pad(int slot)
{
    if (slot < 0 || !pads[slot]) return;
    SDL_CloseGamepad(pads[slot]);
    pads[slot] = NULL;
}

static bool export_report(void)
{
    if (!report_path || !temporary_path) return false;
    int seconds = -1, percent = -1, frames = -1;
    SDL_PowerState power = SDL_GetPowerInfo(&seconds, &percent);
    SDL_AudioSpec spec;
    SDL_zero(spec);
    if (audio && !SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(audio), &spec, &frames)) {
        SDL_zero(spec);
        frames = -1;
    }
    int queued = queued_bytes();
    /* Queue contains input-format bytes, NOT hardware playback latency. */
    long long queue_us = queued < 0 ? -1 : (long long)queued * 1000000 / (RATE * (int)sizeof(float));
    long long period_us = frames > 0 && spec.freq > 0 ?
        (long long)frames * 1000000 / spec.freq : -1;
    FILE *f = fopen(temporary_path, "w");
    if (!f) return false;
    int sdk = -1;
#ifdef SDL_PLATFORM_ANDROID
    sdk = SDL_GetAndroidSDKVersion();
#endif
    fprintf(f, "{\"schema\":2,\"probe_version\":\"0.5.0\",\"uptime_ms\":%llu,",
            (unsigned long long)SDL_GetTicks());
    fprintf(f, "\"system\":{\"android_sdk\":%d,\"logical_cpu_cores\":%d,\"ram_mib\":%d,\"battery_state\":%d,\"battery_percent\":%d,\"battery_seconds\":%d},",
            sdk, SDL_GetNumLogicalCPUCores(), SDL_GetSystemRAM(), (int)power, percent, seconds);
    fprintf(f, "\"graphics\":{\"frames_last_sample\":%u,\"fps_milli\":%u,\"process_rss_kib\":%ld},",
            graphics_frames, graphics_fps_milli, graphics_rss);
    fprintf(f, "\"audio\":{\"available\":%s,\"queued_bytes\":%d,\"queued_input_us\":%lld,\"device_period_us\":%lld,\"device_rate\":%d,\"device_channels\":%d,\"last_enqueue_us\":%lld,\"tones\":%u,\"errors\":%u},",
            audio ? "true" : "false", queued, queue_us, period_us, spec.freq, spec.channels,
            (long long)enqueue_us, tone_count, audio_errors);
    fprintf(f, "\"runtime\":");
    probe_runtime_json(f, runtime);
    fprintf(f, ",\"audio_stability\":{\"queue_peak_input_bytes\":%u,\"drain_completed\":%u,"
            "\"drain_canceled\":%u,\"drain_stalled\":%u,\"queue_errors\":%u,"
            "\"last_observed_drain_us\":%lld,\"route_events\":%u,\"open_ok\":%u,"
            "\"open_failed\":%u,\"retry_pending\":%s,\"retry_attempts\":%u},",
            queue_peak, drain_ok, drain_canceled, drain_stalled, queue_errors,
            (long long)last_drain_us, audio_route_events, audio_open_ok, audio_open_failed,
            reopen_requested ? "true" : "false", retries);
    fprintf(f, "\"input\":{\"gamepad_subsystem\":%s,\"axis_events\":%u,\"button_events\":%u,\"rumble_requests_ok\":%u,\"rumble_requests_failed\":%u,\"gamepads\":[",
            gamepads_ready ? "true" : "false", axis_events, button_events, rumble_ok, rumble_errors);
    bool comma = false;
    for (int i = 0; i < PAD_LIMIT; ++i) {
        if (!pads[i]) continue;
        fprintf(f, "%s{\"slot\":%d,\"connection_state\":%d,\"axes\":[", comma ? "," : "",
                i, (int)SDL_GetGamepadConnectionState(pads[i]));
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT; ++a)
            fprintf(f, "%s%d", a ? "," : "", (int)SDL_GetGamepadAxis(pads[i], (SDL_GamepadAxis)a));
        fprintf(f, "],\"buttons\":[");
        for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; ++b)
            fprintf(f, "%s%s", b ? "," : "", SDL_GetGamepadButton(pads[i], (SDL_GamepadButton)b) ? "true" : "false");
        fprintf(f, "]}");
        comma = true;
    }
    fprintf(f, "]}}\n");
    bool ok = !ferror(f);
    if (fclose(f) != 0) ok = false;
    if (ok && rename(temporary_path, report_path) == 0) return true;
    remove(temporary_path);
    return false;
}

void system_probe_init(ProbeRuntime *state)
{
    runtime = state;
    char *pref = SDL_GetPrefPath("SDLProbe", "Diagnostics");
    if (pref) {
        if (SDL_asprintf(&report_path, "%sreport.json", pref) < 0) report_path = NULL;
        if (SDL_asprintf(&temporary_path, "%sreport.tmp", pref) < 0) temporary_path = NULL;
        SDL_free(pref);
    }
    if (report_path) SDL_Log("report path=%s", report_path);
    audio_ready = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (audio_ready && !open_audio()) request_reopen();
    if (!audio) SDL_Log("audio unavailable: %s", SDL_GetError());
    else SDL_Log("audio driver=%s; tap upper-left corner for quiet test tone", SDL_GetCurrentAudioDriver());
    gamepads_ready = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (gamepads_ready) {
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        if (ids) {
            for (int i = 0; i < count; ++i) open_pad(ids[i]);
            SDL_free(ids);
        }
    } else SDL_Log("gamepad unavailable: %s", SDL_GetError());
    last_report = SDL_GetTicksNS();
}

void system_probe_event(const SDL_Event *event)
{
    switch (event->type) {
    case SDL_EVENT_AUDIO_DEVICE_ADDED:
    case SDL_EVENT_AUDIO_DEVICE_REMOVED:
    case SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED:
        if (!event->adevice.recording) {
            ++audio_route_events;
            if (audio && event->type == SDL_EVENT_AUDIO_DEVICE_REMOVED &&
                event->adevice.which == SDL_GetAudioStreamDevice(audio)) request_reopen();
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED: open_pad(event->gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED: close_pad(pad_slot(event->gdevice.which)); break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: ++axis_events; break;
    case SDL_EVENT_GAMEPAD_BUTTON_UP: ++button_events; break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        ++button_events;
        int slot = pad_slot(event->gbutton.which);
        if (paused || slot < 0) break;
        if (event->gbutton.button == SDL_GAMEPAD_BUTTON_WEST) tone();
        if (event->gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) {
            if (SDL_RumbleGamepad(pads[slot], 12000, 12000, 150)) ++rumble_ok;
            else { ++rumble_errors; SDL_Log("rumble unavailable: %s", SDL_GetError()); }
        }
        break;
    }
    case SDL_EVENT_FINGER_DOWN:
        if (event->tfinger.x < 0.2f && event->tfinger.y < 0.2f) tone();
        break;
    default: break;
    }
}

void system_probe_background(bool value)
{
    if (paused == value) return;
    paused = value;
    if (audio) {
        if (paused) {
            cancel_pending();
            if (!SDL_PauseAudioStreamDevice(audio) || !SDL_ClearAudioStream(audio)) {
                ++audio_errors;
                request_reopen();
            }
        } else if (!SDL_ResumeAudioStreamDevice(audio)) {
            ++audio_errors;
            request_reopen();
        }
    }
    if (!paused && audio_ready && !audio) {
        /* A new foreground session allows another bounded retry sequence. */
        reopen_requested = false;
        request_reopen();
    }
    if (paused) {
        for (int i = 0; i < PAD_LIMIT; ++i)
            if (pads[i]) SDL_RumbleGamepad(pads[i], 0, 0, 0);
    }
}

void system_probe_graphics(unsigned frames, unsigned fps_milli, long rss_kib)
{
    graphics_frames = frames;
    graphics_fps_milli = fps_milli;
    graphics_rss = rss_kib;
}

void system_probe_tick(void)
{
    Uint64 now = SDL_GetTicksNS();
    if (paused) return;
    if (audio_ready && reopen_requested && now >= retry_at) {
        ++retries;
        if (open_audio() || retries >= AUDIO_MAX_RETRIES) reopen_requested = false;
        else retry_at = now + AUDIO_RETRY_NS;
    }
    if (audio && now - last_audio_poll >= AUDIO_POLL_NS) {
        last_audio_poll = now;
        int queue = queued_bytes();
        if (queue < 0) {
            ++queue_errors;
            request_reopen();
        } else if (pending) {
            if ((unsigned)queue > queue_peak) queue_peak = (unsigned)queue;
            if (queue == 0) {
                ++drain_ok;
                last_drain_us = (Sint64)((now - pending_since) / 1000);
                pending = false;
            } else if (now - pending_since >= AUDIO_STALL_NS) {
                ++drain_stalled;
                pending = false;
                SDL_Log("audio input queue failed to drain; reopening default output");
                request_reopen();
            }
        }
    }
    if (now - last_report < REPORT_NS) return;
    last_report = now;
    if (!export_report()) SDL_Log("JSON report write failed");
    SDL_Log("system audio_queue_bytes=%d tones=%u axis_events=%u button_events=%u",
            queued_bytes(), tone_count, axis_events, button_events);
}

void system_probe_quit(void)
{
    system_probe_background(true);
    if (report_path && !export_report()) SDL_Log("final JSON report write failed");
    for (int i = 0; i < PAD_LIMIT; ++i) close_pad(i);
    close_audio();
    if (audio_ready) SDL_QuitSubSystem(SDL_INIT_AUDIO);
    if (gamepads_ready) SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_free(report_path);
    SDL_free(temporary_path);
}
