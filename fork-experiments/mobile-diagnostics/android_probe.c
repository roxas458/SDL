/* AI-assisted, independent fork experiment. Not for upstream submission.
 * Distributed under the zlib license in ../../LICENSE.txt. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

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

int main(int argc, char **argv)
{
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    SDL_Event event;
    bool watch = false, running = true, dirty = true, reset = false;
    bool was_background = false, finger = false;
    float x = 0.5f, y = 0.5f;
    SDL_TouchID touch_id = 0;
    SDL_FingerID finger_id = 0;
    int status = 1;
    (void)argc; (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO)) goto failure;
    if (!SDL_AddEventWatch(lifecycle, NULL)) goto failure;
    watch = true;
    SDL_Log("requested renderer: %s", PROBE_RENDERER);
    for (int i = 0; i < SDL_GetNumRenderDrivers(); ++i)
        SDL_Log("compiled renderer: %s", SDL_GetRenderDriver(i));

    window = SDL_CreateWindow("SDL Android probe 0.2.0", 640, 480,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!window) goto failure;
    renderer = SDL_CreateRenderer(window, PROBE_RENDERER);
    if (!renderer) goto failure; /* No silent backend fallback. */
    texture = make_texture(renderer);
    if (!texture) goto failure;
    report(window, renderer);

    while (running) {
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED: running = false; break;
            case SDL_EVENT_DID_ENTER_FOREGROUND:
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            case SDL_EVENT_WINDOW_EXPOSED: dirty = true; break;
            case SDL_EVENT_RENDER_TARGETS_RESET:
            case SDL_EVENT_RENDER_DEVICE_RESET:
                SDL_Log("renderer reset event: %u", (unsigned)event.type);
                reset = true; dirty = true; break;
            case SDL_EVENT_RENDER_DEVICE_LOST:
                SDL_Log("renderer device lost (unrecoverable)");
                goto cleanup;
            case SDL_EVENT_FINGER_DOWN:
            case SDL_EVENT_FINGER_MOTION:
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                if (event.type == SDL_EVENT_FINGER_DOWN && !finger) {
                    finger = true;
                    touch_id = event.tfinger.touchID;
                    finger_id = event.tfinger.fingerID;
                }
                if (event.type != SDL_EVENT_FINGER_MOTION)
                    SDL_Log("touch event=%u device=%lld finger=%lld x=%.3f y=%.3f pressure=%.3f",
                            (unsigned)event.type, (long long)event.tfinger.touchID,
                            (long long)event.tfinger.fingerID, (double)event.tfinger.x,
                            (double)event.tfinger.y, (double)event.tfinger.pressure);
                if (finger && touch_id == event.tfinger.touchID &&
                    finger_id == event.tfinger.fingerID) {
                    x = event.tfinger.x; y = event.tfinger.y;
                    if (event.type == SDL_EVENT_FINGER_UP ||
                        event.type == SDL_EVENT_FINGER_CANCELED) finger = false;
                    dirty = true;
                }
                break;
            default: break;
            }
        }
        if (!running) break;
        if (SDL_GetAtomicInt(&background)) {
            was_background = true;
            finger = false;
            SDL_Delay(50);
            continue;
        }
        if (was_background) {
            was_background = false;
            dirty = true;
            report(window, renderer);
        }
        if (reset) {
            SDL_DestroyTexture(texture);
            texture = make_texture(renderer);
            if (!texture) goto failure;
            reset = false;
            SDL_Log("diagnostic texture recreated");
        }
        if (dirty) {
            int w, h;
            if (!SDL_GetRenderOutputSize(renderer, &w, &h)) goto failure;
            if (w > 0 && h > 0) {
                SDL_FRect sample = { 12, 12, 96, 96 };
                SDL_FRect marker = { x * w - 24, y * h - 24, 48, 48 };
                if (!SDL_SetRenderDrawColor(renderer, 25, 45, 70, 255) ||
                    !SDL_RenderClear(renderer) ||
                    !SDL_RenderTexture(renderer, texture, NULL, &sample) ||
                    !SDL_SetRenderDrawColor(renderer, 255, 185, 60, 255) ||
                    (finger && !SDL_RenderFillRect(renderer, &marker)) ||
                    !SDL_RenderPresent(renderer)) {
                    SDL_Log("render failed: %s", SDL_GetError());
                    /* A pending lifecycle transition can temporarily invalidate output.
                       Retry on subsequent events rather than claiming recovery. */
                    if (!SDL_GetAtomicInt(&background)) goto failure;
                } else {
                    dirty = false;
                }
            }
        }
        SDL_Delay(16);
    }
    status = 0;
    goto cleanup;
failure:
    SDL_Log("probe failed: %s", SDL_GetError());
cleanup:
    if (watch) SDL_RemoveEventWatch(lifecycle, NULL);
    if (texture) SDL_DestroyTexture(texture);
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
