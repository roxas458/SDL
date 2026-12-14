/*
 * Independent fork experiment; not intended for upstream submission.
 * AI-assisted source, distributed under the zlib license in ../../LICENSE.txt.
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

static void report_display(SDL_Window *window, SDL_Renderer *renderer)
{
    int w = 0, h = 0, pw = 0, ph = 0, rw = 0, rh = 0;
    const char *video = SDL_GetCurrentVideoDriver();
    const char *name = SDL_GetRendererName(renderer);

    SDL_Log("Video driver: %s; renderer: %s",
            video ? video : "(unknown)", name ? name : "(unknown)");
    if (SDL_GetWindowSize(window, &w, &h)) {
        SDL_Log("Window: %dx%d", w, h);
    } else {
        SDL_Log("Window size unavailable: %s", SDL_GetError());
    }
    if (SDL_GetWindowSizeInPixels(window, &pw, &ph)) {
        SDL_Log("Window pixels: %dx%d", pw, ph);
    } else {
        SDL_Log("Pixel size unavailable: %s", SDL_GetError());
    }
    if (SDL_GetRenderOutputSize(renderer, &rw, &rh)) {
        SDL_Log("Render output: %dx%d", rw, rh);
    } else {
        SDL_Log("Render output unavailable: %s", SDL_GetError());
    }
    SDL_Log("Display ID: %u; pixel density: %.3f; display scale: %.3f",
            (unsigned)SDL_GetDisplayForWindow(window),
            (double)SDL_GetWindowPixelDensity(window),
            (double)SDL_GetWindowDisplayScale(window));
}

static bool draw(SDL_Renderer *renderer)
{
    return SDL_SetRenderDrawColor(renderer, 25, 45, 70, 255) &&
           SDL_RenderClear(renderer) && SDL_RenderPresent(renderer);
}

int main(int argc, char **argv)
{
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Event event;
    bool running = true;
    int status = 0;
    (void)argc;
    (void)argv;

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    if (!SDL_CreateWindowAndRenderer("SDL3 display diagnostics", 640, 480,
            SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
            &window, &renderer)) {
        SDL_Log("Window/renderer creation failed: %s", SDL_GetError());
        status = 1;
        goto cleanup;
    }
    report_display(window, renderer);
    if (!draw(renderer)) {
        SDL_Log("Initial render failed: %s", SDL_GetError());
        status = 1;
        goto cleanup;
    }

    while (running) {
        if (!SDL_WaitEvent(&event)) {
            SDL_Log("Event wait failed: %s", SDL_GetError());
            status = 1;
            break;
        }
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            running = false;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            report_display(window, renderer);
            /* fall through */
        case SDL_EVENT_WINDOW_EXPOSED:
            if (!draw(renderer)) {
                SDL_Log("Render failed: %s", SDL_GetError());
                status = 1;
                running = false;
            }
            break;
        default:
            break;
        }
    }

cleanup:
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
