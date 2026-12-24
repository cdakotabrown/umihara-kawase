/* Umihara Kawase in a window: start-up, picture, sound, timing, save states. The menu is in menu.c, keys and controllers in
 * ui_input.c, settings in settings.c. How to play and all keys: docs/playing.md.
 *
 *   umihara [ROM or umihara.pak] [--fullscreen] [--folder PATH] [--import ROM PAK] [--export PAK FOLDER] [--build FOLDER PAK]
 *
 * For tests (tools/check_frontend.py), environment variables: UMI_ACTIONS="tick:action,..." (see script_action), UMI_FAST=1 no
 * waiting, UMI_NEW=1 no offer to go on with the last game, UMI_PAK=1 plays from umihara.pak without unpacking it, UMI_LOG=1 prints what the player is told. A tick is one picture shown, of the
 * game or of the menu. */
#define SDL_MAIN_HANDLED
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "settings.h"
#include "ui_sound.h"
#include "assets_files.h"
#include "host.h"
#include "state.h"
#include "video.h"
#include "snes/snes.h"
#include "../c/line.h"

enum { LINES = 224 };

SDL_Window *window;
SDL_Renderer *renderer;
static SDL_Texture *texture, *scaled, *line_shade, *column_shade;
static u32 pixels[VIEW_MAX * LINES];
static int picture_width = 256;                       /* of what is in `pixels` */
static bool testing_fast, test_log;
static bool unfocused, minimised, playing, settings_changed, folder_ok;
static char message[256], next_message[160];
static uint32_t message_end;
static unsigned long tick;

void say(const char *format, ...) {
    va_list a;
    va_start(a, format);
    vsnprintf(message, sizeof message, format, a);
    va_end(a);
    size_t length = strlen(message);
    message_end = SDL_GetTicks() + 3000 + (length > 40 ? (length - 40) * 50 : 0);
    if (test_log) { printf("%lu say: %s\n", tick, message); fflush(stdout); }
}
void say_next(const char *text) { snprintf(next_message, sizeof next_message, "%s", text); }
void window_test_note(const char *page, const char *item) {
    static char last[200];
    char now[200];
    snprintf(now, sizeof now, "%s / %s", page, item);
    if (!test_log || !strcmp(now, last)) return;
    strcpy(last, now);
    printf("%lu menu: %s\n", tick, now);
    fflush(stdout);
}

/* ================================================ battery RAM ================================================ */

static u8 saved_sram[sizeof sram], seen_sram[sizeof sram];
static bool blank(const char *p, size_t n) { return n == 0 || (!memcmp(p, p + 1, n - 1) && (*p == 0 || *p == '\xFF')); }
static void sram_load(void) {
    static const char *const names[] = { "umihara.srm", "umihara.srm.bak" };
    for (int i = 0; i < 2; i++) {
        size_t size;
        char *data = player_read(player_path(names[i]), 1 << 16, &size);
        bool good = data && size == sizeof sram && (i || !blank(data, size));      /* empty: what a power cut can leave; a game's never is */
        if (data && !good && !i && size) {            /* perhaps somebody can still make something of it */
            char aside[1200];
            snprintf(aside, sizeof aside, "%s", player_path("umihara.srm.damaged"));
            if (!blank(data, size)) player_write(aside, data, size);
        }
        if (good) memcpy(sram, data, size);
        free(data);
        if (good) {
            if (i) say("umihara.srm was missing or damaged; the copy from the last start is used");
            else player_write(player_path(names[1]), sram, sizeof sram);
            break;
        }
    }
    memcpy(saved_sram, sram, sizeof sram);
}
static void sram_save(bool now) {
    static uint32_t again;                            /* writing failed: when to try once more; 0 = it did not */
    if (state_replaced_sram) {                        /* an old state brought old recordings with it: keep the present ones too */
        state_replaced_sram = false;
        char name[48];
        bool kept = false;
        for (int n = 1; n < 100 && !kept; n++) {      /* never over an earlier copy: that may be the one with the good recordings */
            snprintf(name, sizeof name, n == 1 ? "umihara.srm.before-load" : "umihara.srm.before-load-%d", n);
            size_t size;
            char *there = player_read(player_path(name), 1 << 16, &size);
            if (there || file_exists(player_path(name))) kept = there && size == sizeof saved_sram && !memcmp(there, saved_sram, size);
            else { if (!player_write(player_path(name), saved_sram, sizeof saved_sram)) break; kept = true; }
            free(there);
        }
        if (kept) say("Older recordings came back; yours are in %s", name);
        else say("Older recordings came back, and yours could not be kept");
    }
    bool still = !memcmp(seen_sram, sram, sizeof sram);           /* the game is not in the middle of writing */
    memcpy(seen_sram, sram, sizeof sram);
    if (!memcmp(saved_sram, sram, sizeof sram) || !(still || now)) return;
    if (again && !now && (int32_t)(SDL_GetTicks() - again) < 0) return;
    if (player_write(player_path("umihara.srm"), sram, sizeof sram)) {
        if (again) say("The recordings are saved now");
        again = 0;
        memcpy(saved_sram, sram, sizeof sram);
    } else {
        if (!again) say("The recordings cannot be saved: umihara.srm is not writable. I keep trying");
        again = (SDL_GetTicks() + 10000) | 1;
    }
}

/* ================================================ picture ================================================ */

const uint32_t *window_picture(int *w) { *w = picture_width; return pixels; }

static void free_texture(SDL_Texture **t) { if (*t) SDL_DestroyTexture(*t); *t = NULL; }
static void free_textures(void) { free_texture(&texture); free_texture(&scaled); free_texture(&line_shade); free_texture(&column_shade); }
static void have_texture(SDL_Texture **t, int access, int w, int h, SDL_ScaleMode mode) {
    int tw = 0, th = 0;
    if (*t) SDL_QueryTexture(*t, NULL, NULL, &tw, &th);
    if (tw != w || th != h) {
        free_texture(t);
        *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, access, w, h);
    }
    if (*t) SDL_SetTextureScaleMode(*t, mode);
}
static double pixel_shape(void) { return settings.square_pixels ? 1 : 7.0 / 6; }      /* 256 x 224 on a 4:3 screen */

/* the width of view the settings ask for, in the window as it is */
static int wanted_view(void) {
    int w, h;
    if (host_parity) return 256;
    SDL_GetRendererOutputSize(renderer, &w, &h);
    switch (setting_now(&settings.view)) {
    case VIEW_16_10: return video_width_for(16.0 / 10, pixel_shape());
    case VIEW_16_9:  return video_width_for(16.0 / 9, pixel_shape());
    case VIEW_FIT:   return video_width_for((double)w / (h ? h : 1), pixel_shape());
    default:         return 256;
    }
}

/* Dark gaps between the lines, and for the CRT look the red, green and blue stripes: two thin textures multiplied onto the picture */
static void draw_shades(const SDL_Rect *to, bool crt) {
    static SDL_Rect made;
    static bool made_crt;
    if (to->h < LINES * 2) return;                    /* no room for gaps */
    if (!line_shade || !column_shade || made.w != to->w || made.h != to->h || made_crt != crt) {
        u32 *p = malloc((to->w > to->h ? to->w : to->h) * 4);
        have_texture(&line_shade, SDL_TEXTUREACCESS_STATIC, 1, to->h, SDL_ScaleModeNearest);
        have_texture(&column_shade, SDL_TEXTUREACCESS_STATIC, to->w, 1, SDL_ScaleModeNearest);
        for (int y = 0; y < to->h; y++) {
            double at = (y + 0.5) * LINES / to->h, off = 2 * fabs(at - floor(at) - 0.5);     /* 0 in the middle of a line, 1 between two */
            int v = 255 * (1 - (crt ? 0.55 : 0.45) * off * off * off);
            p[y] = v << 16 | v << 8 | v;
        }
        if (line_shade) SDL_UpdateTexture(line_shade, NULL, p, 4);
        int stripe = to->h / 700 + 1;
        for (int x = 0; x < to->w; x++) {
            static const u32 mask[3] = { 0xFFDCDC, 0xDCFFDC, 0xDCDCFF };
            p[x] = crt ? mask[x / stripe % 3] : 0xFFFFFF;
        }
        if (column_shade) SDL_UpdateTexture(column_shade, NULL, p, to->w * 4);
        free(p);
        made = *to; made_crt = crt;
    }
    if (crt && texture) {                             /* bright parts glow a little; this also makes up for the gaps */
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_ADD);
        SDL_SetTextureColorMod(texture, 60, 60, 60);
        SDL_RenderCopy(renderer, texture, NULL, to);
        SDL_SetTextureColorMod(texture, 255, 255, 255);
        SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    }
    SDL_SetTextureBlendMode(line_shade, SDL_BLENDMODE_MOD);
    SDL_SetTextureBlendMode(column_shade, SDL_BLENDMODE_MOD);
    SDL_RenderCopy(renderer, line_shade, NULL, to);
    if (crt) SDL_RenderCopy(renderer, column_shade, NULL, to);
}

void window_draw_game(void) {
    ui_begin(renderer);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    if (!playing) return;
    have_texture(&texture, SDL_TEXTUREACCESS_STREAMING, picture_width, LINES, SDL_ScaleModeNearest);
    if (!texture) return;
    SDL_UpdateTexture(texture, NULL, pixels, picture_width * 4);
    double shape = picture_width * pixel_shape() / LINES;
    int h = ui_h, w = lround(h * shape), mode = settings.scaling;
    if (w > ui_w) { w = ui_w; h = lround(w / shape); }
    if (mode == SCALE_INTEGER && h >= LINES) { h = h / LINES * LINES; w = lround(h * shape); }
    SDL_Rect to = { (ui_w - w) / 2, (ui_h - h) / 2, w, h };
    if (mode == SCALE_SMOOTH) {
        SDL_SetTextureScaleMode(texture, SDL_ScaleModeLinear);
        SDL_RenderCopy(renderer, texture, NULL, &to);
        return;
    }
    /* enlarge by a whole number with hard edges, then smoothly the rest of the way: every pixel looks the same size */
    int times = (h + LINES - 1) / LINES;
    times = times < 1 ? 1 : times > 8 ? 8 : times;
    if (w == picture_width * times && h == LINES * times) SDL_RenderCopy(renderer, texture, NULL, &to);
    else {
        have_texture(&scaled, SDL_TEXTUREACCESS_TARGET, picture_width * times, LINES * times, SDL_ScaleModeLinear);
        if (scaled && !SDL_SetRenderTarget(renderer, scaled)) {
            SDL_RenderCopy(renderer, texture, NULL, NULL);
            SDL_SetRenderTarget(renderer, NULL);
            SDL_RenderCopy(renderer, scaled, NULL, &to);
        } else SDL_RenderCopy(renderer, texture, NULL, &to);
    }
    if (mode == SCALE_SCANLINES || mode == SCALE_CRT) draw_shades(&to, mode == SCALE_CRT);
}
static void tag(float y, const char *text, bool right) {
    float u = ui_unit, size = 15 * u, room = ui_w - 40 * u, w = ui_text_width(size, text);
    if (w > room) w = room;
    float x = right ? ui_w - w - 22 * u : 10 * u;
    ui_round(x, y, w + 12 * u, 24 * u, 6 * u, 0xC8101A26);
    ui_text(x + 6 * u, y + 2 * u, size, room, UI_LEFT, 0xFFF4F1E8, text);
}
const char *window_message(void) {
    if ((int32_t)(message_end - SDL_GetTicks()) > 0) return message;
    if (!*next_message) return "";
    say("%s", next_message);
    *next_message = 0;
    return message;
}
void window_draw_message(void) {
    if (!*window_message()) return;
    float u = ui_unit, size = 15 * u, room = ui_w - 40 * u;
    if (ui_text_width(size, message) <= room) { tag(ui_h - 34 * u, message, false); return; }
    float h = ui_paragraph(0, 0, size, room, 0, message);
    ui_round(10 * u, ui_h - h - 14 * u, room + 12 * u, h + 4 * u, 6 * u, 0xC8101A26);
    ui_paragraph(16 * u, ui_h - h - 12 * u, size, room, 0xFFF4F1E8, message);
}

/* ---- screenshots ---- */
static void screenshot(void) {
    char name[64];
    folder_create(player_path("screenshots"));
    for (int n = 1; n < 100000; n++) {
        snprintf(name, sizeof name, "screenshots/umihara-%04d.png", n);
        if (!file_exists(player_path(name))) break;
    }
    if (screenshot_write(player_path(name), pixels, picture_width, LINES)) say("Saved %s", name);
    else say("The screenshot cannot be saved in %s", player_folder);
}
static char test_shot[1024];                          /* the next picture as the player sees it, into this file */
static void take_test_shot(void) {
    if (!*test_shot) return;
    u32 *p = malloc(ui_w * ui_h * 4);
    SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_XRGB8888, p, ui_w * 4);
    printf("%lu shot: %s %dx%d %s\n", tick, test_shot, ui_w, ui_h, screenshot_write(test_shot, p, ui_w, ui_h) ? "ok" : "FAILED");
    fflush(stdout);
    free(p);
    *test_shot = 0;
}

/* ================================================ time ================================================ */

static uint64_t next_picture;
static bool by_display;                               /* the display's own rhythm is close enough to follow */
static int refresh_rate;
static double lately_late;                            /* the most a picture was late in the last seconds, in ms: for the log */
static double imagined_display;                       /* for tests, UMI_DISPLAY=Hz: presenting waits like a display of this rate */

static void look_at_display(void) {
    SDL_DisplayMode mode;
    int display = SDL_GetWindowDisplayIndex(window);
    refresh_rate = display >= 0 && !SDL_GetCurrentDisplayMode(display, &mode) ? mode.refresh_rate : 0;
    if (getenv("UMI_DISPLAY")) refresh_rate = imagined_display = atof(getenv("UMI_DISPLAY"));
    /* a display slower than the game must not hold it back; one of 59.94 Hz calls itself 59 */
    bool wait = settings.vsync && !testing_fast && (refresh_rate == 0 || refresh_rate >= 59);
    bool waits = (!SDL_RenderSetVSync(renderer, wait) || imagined_display) && wait;
    if (!waits) imagined_display = 0;
    /* Faster displays do not set the pace, not even at 120 or 240 Hz: showing each picture 2 or 4 times to follow them came late again and
     * again on a real one of 239 Hz, and pictures were left out */
    by_display = waits && (refresh_rate == 59 || refresh_rate == 60);
    if (test_log) {
        SDL_RendererInfo info = { 0 };
        SDL_GetRendererInfo(renderer, &info);
        printf("%lu display: %d Hz, vsync %d, follow %d, %s\n", tick, refresh_rate, waits, by_display, info.name);
    }
}
/* Wait for the next picture's time. If the display sets the pace (its 60.0 Hz instead of 60.0988 is 0.16 %, the sound follows),
 * presenting has already waited, and this only stops a display that does not wait after all. */
static void pace(double speed) {
    uint64_t second = SDL_GetPerformanceFrequency(), now = SDL_GetPerformanceCounter();
    uint64_t period = second / (host_frame_rate * speed), slack = by_display && speed == 1 ? period : 0;
    double late = ((double)now - (double)(next_picture + period - slack)) * 1000 / second;       /* following a display, pictures come up to `slack` early */
    lately_late = late > lately_late ? late : lately_late * 0.995;
    next_picture += period;
    if (testing_fast || now > next_picture + (slack ? 0 : 4 * period)) {      /* much too late: go on from here rather than hurry after it */
        if (test_log && !testing_fast) printf("%lu late: %.2f ms given up\n", tick, (now - next_picture) * 1000.0 / second);
        next_picture = now;
        return;
    }
    uint64_t until = next_picture - slack;
    if (now >= until) return;
    uint64_t ms = (until - now) * 1000 / second;
    if (ms > 1) SDL_Delay((uint32_t)ms - 1);
    while (SDL_GetPerformanceCounter() < until) {}
}

/* ================================================ sound ================================================ */

static SDL_AudioDeviceID audio;
static int audio_rate = 48000, audio_target;          /* frames that should be waiting when the next ones come */
static double audio_level;
static int16_t last_sample[2];
static bool audio_running;
static uint32_t audio_retry;
static unsigned long audio_gaps;
static int audio_most;

/* For tests, UMI_SOUND_CLOCK=n: an imagined device whose clock is n millionths fast. (SDL's dummy driver is off by percents.) */
static bool sound_imagined;
static double imagined_rate;
static int64_t imagined_put, imagined_taken;
static int sound_waiting(void) {
    static uint64_t begin;
    if (!sound_imagined) return SDL_GetQueuedAudioSize(audio) / 4;
    if (!begin) begin = SDL_GetPerformanceCounter();
    int64_t block = (int64_t)((SDL_GetPerformanceCounter() - begin) / (double)SDL_GetPerformanceFrequency() * imagined_rate) / 512 * 512;
    if (block > imagined_taken) imagined_taken = block;
    if (imagined_put < imagined_taken) imagined_put = imagined_taken;       /* it played silence */
    return imagined_put - imagined_taken;
}
static void sound_put(const int16_t *s, int n) { if (sound_imagined) imagined_put += n; else SDL_QueueAudio(audio, s, n * 4); }

static void sound_open(void) {
    static const int block[] = { 256, 512, 1024 }, target[] = { 512, 1024, 3072 };
    SDL_AudioSpec want = { .freq = 48000, .format = AUDIO_S16SYS, .channels = 2, .samples = block[settings.latency] }, have;
    if (audio) SDL_CloseAudioDevice(audio);
    audio_running = false;
    audio_retry = SDL_GetTicks() + 2000;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO)) return;
    audio = SDL_OpenAudioDevice(NULL, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (!audio) return;
    audio_rate = have.freq;
    if (getenv("UMI_SOUND_CLOCK")) { sound_imagined = true; imagined_rate = audio_rate * (1 + atof(getenv("UMI_SOUND_CLOCK")) / 1e6); }
    audio_target = target[settings.latency] > have.samples * 3 / 2 ? target[settings.latency] : have.samples * 3 / 2;
    SDL_PauseAudioDevice(audio, 0);
}
static void sound_quiet(void) {                       /* stop without a click; the device goes on with silence */
    int16_t fade[2 * 256];
    if (!audio_running) return;
    for (int i = 0; i < 256; i++) for (int c = 0; c < 2; c++) fade[2 * i + c] = last_sample[c] * (255 - i) / 256;
    sound_put(fade, 256);
    audio_running = false;
}
static void sound_queue(int16_t *s, int n) {
    double gain = settings.volume * settings.volume / 10000.0;
    int waiting = sound_waiting();
    if (audio_running && waiting > audio_most) audio_most = waiting;
    if (!n) return;
    if (audio_running && !waiting && !testing_fast) {
        audio_gaps++;
        if (audio_target < 3072) audio_target += 256;             /* this computer is often late: keep more in hand */
        double late = ((double)SDL_GetPerformanceCounter() - (double)next_picture) * 1000 / SDL_GetPerformanceFrequency() + (by_display ? 1000 / host_frame_rate : 0);
        if (test_log) printf("%lu gap in the sound, picture %.1f ms late, others lately up to %.1f\n", tick, late, late > lately_late ? late : lately_late);
    }
    if (!audio_running || !waiting) {                 /* begin, or begin again after a gap: fill up to the target and fade in */
        static const int16_t silence[2 * 4096];
        int missing = audio_target - waiting;
        if (missing > 0) sound_put(silence, missing < 4096 ? missing : 4096);
        for (int i = 0; i < 256 && i < n; i++) for (int c = 0; c < 2; c++) s[2 * i + c] = s[2 * i + c] * i / 256;
        audio_level = audio_target;
        audio_running = true;
    } else if (waiting > audio_target * 4 + 4096) {   /* far too much: the computer slept, or we ran too fast */
        SDL_ClearQueuedAudio(audio);
        audio_running = false;
    } else audio_level += (waiting - audio_level) * 0.02;
    if (gain < 1) for (int i = 0; i < 2 * n; i++) s[i] = s[i] * gain;
    last_sample[0] = s[2 * n - 2]; last_sample[1] = s[2 * n - 1];
    sound_put(s, n);
    /* The sound card's clock is never exactly ours: make up to half a percent more or less, which nobody hears. All of it is used once
     * 0.4 of the target is missing: a clock 0.3 % fast must not eat most of what is in hand before that is noticed. */
    double error = (audio_target - audio_level) / (audio_target * 0.4);
    error = error > 1 ? 1 : error < -1 ? -1 : error;
    static double habit;                              /* what this device turned out to need all the time */
    habit += error * 0.00001;
    habit = habit > 0.004 ? 0.004 : habit < -0.004 ? -0.004 : habit;
    sound_set_rate(audio_rate * (1 + habit + 0.005 * error));
}
static int16_t sound_buffer[2 * 8192];
static int sound_take(void) {
#ifdef SPC700_SOUND
    static int16_t in[2 * 1024], last[2];
    static double at;
    int n = apu_take_samples(in, 1024), m = 0;
    for (; at < n && m < 8192; at += 32040 / stub_rate, m++)
        for (int c = 0, i = at; c < 2; c++) { int from = i ? in[(i - 1) * 2 + c] : last[c]; sound_buffer[m * 2 + c] = from + (in[i * 2 + c] - from) * (at - i); }
    at = at > n ? at - n : 0;
    if (n) memcpy(last, in + (n - 1) * 2, sizeof last);
    return m;
#else
    int n = 0, got;
    do n += got = apu_take_samples(sound_buffer + 2 * n, 1024); while (got == 1024 && n + 1024 <= 8192);
    return n;
#endif
}
static void sound_frame(bool heard) {
    int n = sound_take();
    if (audio && SDL_GetAudioDeviceStatus(audio) == SDL_AUDIO_STOPPED) { SDL_CloseAudioDevice(audio); audio = 0; audio_retry = 0; }
    if (!audio && (int32_t)(SDL_GetTicks() - audio_retry) >= 0 && SDL_GetNumAudioDevices(0) != 0) sound_open();
    if (!audio) return;
    if (heard) sound_queue(sound_buffer, n); else sound_quiet();
}
/* the sound test page calls this once per picture */
void window_sound_test(void) {
    static double part;
    part += audio_rate / host_frame_rate;
    int n = part;
    part -= n;
    sound_test_samples(sound_buffer, n);
    if (audio) sound_queue(sound_buffer, n);
}
void window_sound_stop(void) { if (audio) sound_quiet(); }

/* ================================================ the window ================================================ */

static void window_title(void) { SDL_SetWindowTitle(window, "Umihara Kawase"); }
static bool is_fullscreen(void) { return SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN_DESKTOP; }
static void multiple_size(int lines_times, int *w, int *h) {
    int view = setting_now(&settings.view) == VIEW_FIT ? 256 : wanted_view();
    *h = LINES * lines_times;
    *w = lround(*h * (double)view / LINES * pixel_shape());
}
void window_multiple(int lines_times) {
    int w, h;
    if (is_fullscreen()) window_toggle_fullscreen();
    multiple_size(lines_times, &w, &h);
    SDL_RestoreWindow(window);
    SDL_SetWindowSize(window, w, h);
    settings_changed = true;
}
int window_current_multiple(void) {
    int w, h, mw, mh;
    SDL_GetWindowSize(window, &w, &h);
    if (h % LINES || is_fullscreen()) return 0;
    multiple_size(h / LINES, &mw, &mh);
    return w == mw ? h / LINES : 0;
}
void window_toggle_fullscreen(void) {
    settings.fullscreen = !is_fullscreen();
    if (SDL_SetWindowFullscreen(window, settings.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0)) say("Fullscreen does not work here: %s", SDL_GetError());
    settings.fullscreen = is_fullscreen();
    settings_changed = true;
}
static void view_update(void) {                       /* only between two pictures */
    int w = wanted_view();
    if (w == view_width) return;
    view_width = w;
    if (input_nav_mode && playing) { ppu_fb = pixels; host_draw(); picture_width = view_width; }
}
void window_setting_changed(const int *s) {
    settings_changed = true;
    if (s == &settings.fullscreen) {
        if (settings.fullscreen != is_fullscreen()) window_toggle_fullscreen();
    } else if (s == &settings.vsync) look_at_display();
    else if (s == &settings.latency) { if (audio) sound_open(); }
    else if (s == &settings.view || s == &settings.square_pixels || s == &settings.play_style) {
        int times = window_current_multiple();
        view_update();
        if (!times && !is_fullscreen()) {             /* a window of exactly the old shape follows the new one */
            int w, h;
            SDL_GetWindowSize(window, &w, &h);
            if (h % LINES == 0 && setting_now(&settings.view) != VIEW_FIT) times = h / LINES;
        }
        if (times) window_multiple(times);
    }
    video_sprite_limit = setting_now(&settings.sprite_limit);
    video_stretch_backdrop = host_early = style_enhanced();
    host_steady_water = setting_now(&settings.steady_water);
    video_hud_edges = settings.hud_edges;
    if (input_nav_mode && playing && (s == &settings.sprite_limit || s == &settings.hud_edges || s == &settings.steady_water || s == &settings.play_style)) { ppu_fb = pixels; host_draw(); }
    sound_set_volume(settings.music, settings.effects);
    sound_set_interpolation(setting_now(&settings.interpolation));
    state_rewind_enable(settings.rewind);             /* also in the Original style: it gets the game out of a hang (host.c, rescue) */
}
static void settings_write(void) {
    if (!settings_changed || !folder_ok) return;
    settings_changed = false;
    if (!settings_save(player_path("umihara.ini"))) say("The settings cannot be saved: umihara.ini is not writable");
}
void window_request_reset(void) { host_reset(); say("Reset"); }
static unsigned long left_out;                        /* pictures not shown because of that */
static bool at_checkpoint, quitting;                  /* the only moment for states; the window was closed at another */
static bool offering;                                 /* asking whether to go on with the last game: closed now, it asks again next time */
static void stopped_here(void) {
    bool kept = settings.autosave && enhanced_in_game() && state_autosave(SLOT_STOPPED);
    if (settings.stopped != kept) { settings.stopped = kept; settings_changed = true; }
}
static _Noreturn void leave(int code) {
    editor_leaving(at_checkpoint);
    if (at_checkpoint && !offering && !editor_busy()) stopped_here();
    state_settle();                                   /* in the middle of rewinding, the present recordings are elsewhere */
    sram_save(true);
    settings_write();
    if (test_log) printf("%lu end: sound gaps %lu, waiting %.0f of %d, at most %d, pictures left out %lu\n", tick, audio_gaps, audio_level, audio_target, audio_most, left_out);
    fflush(stdout);
    SDL_Quit();
    exit(code);
}
void window_quit(void) { leave(0); }

double mouse_x, mouse_y, mouse_wheel;
bool mouse_moved, mouse_clicked, mouse_back, mouse_down;
char dropped_file[1024];
static uint32_t mouse_seen;

static void mouse_at(int x, int y) {
    int w, h, ow, oh;
    SDL_GetWindowSize(window, &w, &h);
    SDL_GetRendererOutputSize(renderer, &ow, &oh);
    mouse_x = (x + 0.5) * ow / (w ? w : 1); mouse_y = (y + 0.5) * oh / (h ? h : 1);
}
bool (*window_event_hook)(const SDL_Event *);
static void script(void);
void window_events(void) {
    SDL_Event e;
    script();
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_QUIT:
            if (!playing || at_checkpoint || quitting) leave(0);
            quitting = true;                          /* the frame ends first */
            break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) unfocused = true;
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) { unfocused = false; mouse_clicked = false; }
            if (e.window.event == SDL_WINDOWEVENT_MINIMIZED) minimised = true;
            if (e.window.event == SDL_WINDOWEVENT_RESTORED || e.window.event == SDL_WINDOWEVENT_MAXIMIZED || e.window.event == SDL_WINDOWEVENT_SHOWN) minimised = false;
            if (e.window.event == SDL_WINDOWEVENT_DISPLAY_CHANGED) look_at_display();
            if (e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED && playing) {
                settings.fullscreen = is_fullscreen();
                if (!settings.fullscreen && !(SDL_GetWindowFlags(window) & SDL_WINDOW_MAXIMIZED))
                    SDL_GetWindowSize(window, &settings.window_width, &settings.window_height);
                settings_changed = true;
            }
            break;
        case SDL_RENDER_TARGETS_RESET: free_texture(&scaled); break;
        case SDL_RENDER_DEVICE_RESET: free_textures(); ui_draw_reset(); menu_draw_reset(); editor_draw_reset(); break;
        case SDL_AUDIODEVICEREMOVED:
            if (!e.adevice.iscapture && e.adevice.which == audio) { SDL_CloseAudioDevice(audio); audio = 0; audio_running = false; audio_retry = 0; }
            break;
        case SDL_AUDIODEVICEADDED: if (!e.adevice.iscapture && !audio) audio_retry = 0; break;
        case SDL_MOUSEMOTION: mouse_at(e.motion.x, e.motion.y); mouse_moved = true; mouse_seen = SDL_GetTicks(); break;
        case SDL_MOUSEBUTTONDOWN:
            mouse_at(e.button.x, e.button.y);
            mouse_seen = SDL_GetTicks();
            if (e.button.button == SDL_BUTTON_LEFT) mouse_clicked = mouse_down = mouse_moved = true;
            if (e.button.button == SDL_BUTTON_RIGHT) mouse_back = true;
            break;
        case SDL_MOUSEBUTTONUP: if (e.button.button == SDL_BUTTON_LEFT) mouse_down = false; break;
        case SDL_MOUSEWHEEL: mouse_wheel += e.wheel.preciseY; break;
        case SDL_DROPFILE: snprintf(dropped_file, sizeof dropped_file, "%s", e.drop.file); SDL_free(e.drop.file); break;
        case SDL_KEYDOWN:
            if (!e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_RETURN && e.key.keysym.mod & KMOD_ALT) window_toggle_fullscreen();
            else if (!e.key.repeat && e.key.keysym.scancode == SDL_SCANCODE_F11 && input_nav_mode) window_toggle_fullscreen();
            break;
        }
        if (window_event_hook && window_event_hook(&e)) continue;
        input_event(&e);
    }
    bool show = window_event_hook ? true : input_nav_mode ? !input_last_was_pad() || SDL_GetTicks() - mouse_seen < 2000 : SDL_GetTicks() - mouse_seen < 2000;
    if (SDL_ShowCursor(SDL_QUERY) != show) SDL_ShowCursor(show);
}
static void present(void) {
    SDL_RenderPresent(renderer);
    if (!imagined_display) return;
    double second = SDL_GetPerformanceFrequency(), refresh = second / imagined_display;
    uint64_t next = ceil(SDL_GetPerformanceCounter() / refresh) * refresh;
    while (SDL_GetPerformanceCounter() < next) if (next - SDL_GetPerformanceCounter() > second / 400) SDL_Delay(1);
}
static int refreshes_missed;                          /* a display that sets the pace went on without us so many times */
void window_show(bool in_menu) {
    static uint64_t last;
    tick++;
    if (!minimised) { take_test_shot(); present(); }
    uint64_t now = SDL_GetPerformanceCounter();
    if (by_display && !in_menu && last) {
        int missed = (now - last) * (double)refresh_rate / SDL_GetPerformanceFrequency() - 0.5;
        refreshes_missed = refreshes_missed + missed > 2 ? 2 : refreshes_missed + missed;
    }
    last = in_menu || minimised ? 0 : now;
    if (in_menu) { refreshes_missed = 0; pace(1); }
}

/* ================================================ the game's frames ================================================ */

static bool frozen, rewinding, fast;

static void draw_picture(void) {
    if (minimised) return;
    window_draw_game();
    if (rewinding) tag(10 * ui_unit, "◀◀", true);
    else if (frozen) tag(10 * ui_unit, "Frozen", true);
    else if (fast) tag(10 * ui_unit, "▶▶", true);
    if (editor_tag()) tag(10 * ui_unit, editor_tag(), false);
    if (*enhanced_clocks()) tag(10 * ui_unit, enhanced_clocks(), false);
    window_draw_message();
}

void frontend_yield(void) {}
u16 frontend_pad(int player) {
    if (player == 0) window_events();                 /* as late as possible */
    static u16 last[2];
    u16 pad = input_pad(player);
    /* The window has just lost the keyboard, or the controller is gone: this frame still runs, the checkpoint after it stops the game */
    if ((unfocused && settings.pause_unfocused) || input_pad_going()) return last[player];
    pad = enhanced_pad(player, pad);
    if (player == 0) pad = editor_pad(pad);
    return last[player] = pad;
}
bool frontend_pad_connected(int player) { return player == 0 || input_pad_name(player); }

/* the picture of a frame is complete */
void frontend_frame(void) {
    static unsigned long frames, closing;
    frames++;
    if (quitting && ++closing > 120) leave(0);        /* the game does not get to the end of a frame */
    window_events();
    if (ppu_fb) { picture_width = view_width; draw_picture(); window_show(false); } else tick++;
    sound_frame(!fast);
    if (frames % 60 == 0 && !editor_busy()) sram_save(false);
    pace(fast ? settings.fast_speed : 1);
    view_update();
    bool skip = !fast && refreshes_missed > 0;        /* catch up: this frame without a picture, so without waiting for the display */
    if (skip) { refreshes_missed--; left_out++; }
    ppu_fb = (fast && frames % settings.fast_speed) || minimised || skip ? NULL : pixels;
}

static void rumble(void) {                            /* sfx_pending: the effect the game has just asked for */
    u16 effect = RAM16(0x1A06);
    if (!(effect & 0x8000) || game_flags & GAME_REPLAY) return;   /* a demo or a recording: nobody is playing */
    effect &= 0xFF;
    if (effect == 5 || effect == 6) input_rumble(70, 300);        /* a life lost */
    if (effect == 7) input_rumble(35, 120);                       /* a catch */
}
static int hotkeys(void) {                            /* returns the menu page to open, -1 = none */
    if (editor_busy()) { input_pressed(ACT_QUICK_SAVE); input_pressed(ACT_QUICK_LOAD); input_pressed(ACT_RESET); input_pressed(ACT_RETRY); return -1; }
    if (input_pressed(ACT_QUICK_SAVE)) state_save_slot(0);
    if (input_pressed(ACT_QUICK_LOAD)) state_load_slot(0);
    if (input_pressed(ACT_SCREENSHOT)) screenshot();
    if (input_pressed(ACT_FULLSCREEN)) window_toggle_fullscreen();
    if (input_pressed(ACT_RESET)) return PAGE_ASK;
    if (input_pressed(ACT_PAUSE)) frozen = !frozen;
    if (input_pressed(ACT_RETRY)) enhanced_retry();
    if (input_pressed(ACT_HELP)) return PAGE_HELP;
    if (input_pressed(ACT_MENU) || input_menu_chord() || input_pad_lost()) return PAGE_MAIN;
    return -1;
}
/* The menu, rewinding, a loaded state or another window took the player's fingers away from the button that holds the fishing line. Going on
 * at once would drop her, so the game waits for it. Jump, Start or Select: go on all the same. */
static bool interrupted, picture_old;
void window_state_loaded(void) { interrupted = picture_old = true; enhanced_went_back(false); }
static bool line_waits(void) {
    enum { LINE_BUTTONS = BTN_Y | BTN_A, GO_ON = BTN_B | BTN_X | BTN_START | BTN_SELECT };
    bool holds = game_flags & GAME_RUNNING && !(game_flags & GAME_REPLAY) && !(stage_flags & STAGE_PAUSED) && pad1_held & LINE_BUTTONS
                 && line.flags & LINE_OUT && line.flags & (LINE_HOOKED | LINE_FLYING);
    return holds && !(input_game_held() & (LINE_BUTTONS | GO_ON));
}
/* Between two frames, the only moment for states, rewinding and the menu: the game stands still while we are in here. */
void frontend_checkpoint(void) {
    static bool reached_end, offered;
    at_checkpoint = true;
    if (quitting) leave(0);
    rumble();
    if (!offered) {
        offered = true;
        if (settings.stopped && !getenv("UMI_NEW") && state_slot_used(SLOT_STOPPED)) {
            offering = true;
            menu_run(PAGE_WELCOME);
            offering = false;
            next_picture = SDL_GetPerformanceCounter();
        }
        if (settings.stopped) { settings.stopped = 0; settings_changed = true; settings_write(); }
    }
    enhanced_checkpoint();
    for (;;) {
        if (editor_checkpoint()) { next_picture = SDL_GetPerformanceCounter(); interrupted = frozen = fast = rewinding = picture_old = at_checkpoint = false; return; }
        int page = hotkeys();
        if (page >= 0) {
            sound_quiet();
            menu_run(page);
            settings_write();
            next_picture = SDL_GetPerformanceCounter();
            fast = rewinding = false;
            interrupted = true;
            continue;                                 /* it may have asked for the stage editor */
        }
        rewinding = setting_now(&settings.rewind) && input_held(ACT_REWIND);
        fast = !rewinding && style_enhanced() && input_held(ACT_FAST);
        if (rewinding) enhanced_went_back(false);
        bool wait = unfocused && settings.pause_unfocused;
        if (rewinding && !state_rewind_step()) { if (!reached_end) say("This is as far back as it goes"); reached_end = true; }
        if (!rewinding) reached_end = false;
        interrupted |= rewinding || wait || frozen;
        bool go_on = !rewinding && !wait && (!frozen || input_pressed(ACT_ADVANCE)), hold = go_on && !frozen && interrupted && line_waits();
        if (go_on && !hold) { interrupted = frozen; picture_old = at_checkpoint = false; return; }
        if (audio) sound_quiet();
        ppu_fb = pixels;
        if (rewinding || picture_old) { host_draw(); picture_width = view_width; picture_old = false; }
        draw_picture();
        if (hold) {
            char text[120], button[40];
            snprintf(button, sizeof button, "%s", input_action_label(ACT_Y));
            snprintf(text, sizeof text, "Hold %s to keep the line. %s: go on without", button, input_action_label(ACT_B));
            tag(10 * ui_unit, text, true);
        }
        if (wait) tag(10 * ui_unit, "Paused: the window is in the background", true);
        window_show(true);
        window_events();
        if (wait) { SDL_Delay(testing_fast ? 0 : 30); next_picture = SDL_GetPerformanceCounter(); }
    }
}

/* ================================================ scripted players, for tests ================================================ */

static SDL_Joystick *test_pads[2], *test_pad;          /* test_pad: the one the actions are about, see "pad2" */
static int test_pad_now;
static struct { unsigned long at; SDL_Scancode key; int button; } releases[32];

static void push_key(SDL_Scancode key, bool down) {
    SDL_Event e = { .type = down ? SDL_KEYDOWN : SDL_KEYUP };
    e.key.state = down; e.key.keysym.scancode = key; e.key.keysym.sym = SDL_GetKeyFromScancode(key);
    static bool ctrl;
    if (key == SDL_SCANCODE_LCTRL) ctrl = down;
    e.key.keysym.mod = ctrl ? KMOD_LCTRL : KMOD_NONE;
    SDL_PushEvent(&e);
}
static void push_mouse(int type, const char *at, int button) {
    SDL_Event e = { .type = type };
    int x = 0, y = 0;
    sscanf(at, "%dx%d", &x, &y);
    if (type == SDL_MOUSEMOTION) { e.motion.x = x; e.motion.y = y; } else { e.button.x = x; e.button.y = y; e.button.button = button; }
    SDL_PushEvent(&e);
}
static void push_window(int what) { SDL_Event e = { .type = SDL_WINDOWEVENT }; e.window.event = what; SDL_PushEvent(&e); }
static void release_later(SDL_Scancode key, int button) {
    for (int i = 0; i < 32; i++) if (!releases[i].at) { releases[i].at = tick + 3; releases[i].key = key; releases[i].button = button; return; }
}
#if SDL_VERSION_ATLEAST(2, 24, 0)
static int SDLCALL test_rumble(void *unused, Uint16 low, Uint16 high) { (void)unused; (void)high; printf("%lu rumble: %d\n", tick, low); return 0; }
#endif
/* key=NAME (tap) key+NAME key-NAME   pad+ pad- (plug in, pull out)   button=NAME button+NAME button-NAME   axis=NAME:-100..100
 * pad=1 pad=2 (the pad all of these are about)   pads (prints what the game gets)   line (the fishing line)   field (where the game is)   water (its height)   ed:... (the stage editor, see editor_test)
 *   poke=ADDRESS:VALUE (a byte of the game's memory, hexadecimal)   stuck (as if the game's logic hung)   battery=N (the game writes its battery RAM)
 * tap=NAME (a button, down and up within one frame)   mouse=XxY click=XxY rightclick=XxY wheel=N   shot=FILE size=WxH drop=FILE   focus- focus+ minimise restore   noaudio   memory   quit */
static void script_action(char *a) {
    static const char *const names[] = { "key", "button" };
    for (int i = 0; i < 2; i++) {
        size_t n = strlen(names[i]);
        if (strncmp(a, names[i], n) || !strchr("=+-", a[n])) continue;
        SDL_Scancode key = i ? 0 : SDL_GetScancodeFromName(a + n + 1);
        int button = i ? (int)SDL_GameControllerGetButtonFromString(a + n + 1) : -1;
        if (i ? button < 0 || !test_pad : !key) { printf("%lu script: cannot do %s\n", tick, a); return; }
        if (i) SDL_JoystickSetVirtualButton(test_pad, button, a[n] != '-'); else push_key(key, a[n] != '-');
        if (a[n] == '=') release_later(key, button);
        return;
    }
    char *value = strchr(a, '=');
    if (value) value++;
    if (!strcmp(a, "pad=1") || !strcmp(a, "pad=2")) { test_pads[test_pad_now] = test_pad; test_pad = test_pads[test_pad_now = value[0] - '1']; }
    else if (!strcmp(a, "stuck")) host_most_turns = 0;
    else if (!strncmp(a, "poke=", 5)) { unsigned at = 0, v = 0; if (sscanf(value, "%x:%x", &at, &v) == 2 && at < sizeof wram) wram[at] = v; }
    else if (!strcmp(a, "field")) printf("%lu field: %02X, frame %u, lives %02X, clock %u, state %s, speed %d\n", tick, stage_id, stage_frame, lives, time_left, state_moment(), fast);
    else if (!strncmp(a, "ed:", 3)) { if (!editor_test(a + 3)) printf("%lu script: the editor cannot do %s\n", tick, a); }
    else if (!strcmp(a, "water")) printf("%lu water: %u\n", tick, *(uint16_t *)&wram[0x0BBC]);
    else if (!strcmp(a, "line")) printf("%lu line: %s, rest %d, girl %d, frame %d\n", tick, !(line.flags & LINE_OUT) ? "none" : line.flags & LINE_HOOKED ? "hooked" : "flying", line.rest & 0x7FFF, line.node[(line.chain >> 4) + 1].x, (s16)stage_frame);
    else if (!strcmp(a, "pads")) printf("%lu pads: %04X %04X\n", tick, snes.joy[0], snes.joy[1]);
    else if (!strncmp(a, "battery=", 8)) for (int i = 0; i < (int)sizeof sram; i++) sram[i] = atoi(value) + i * 7;
    else if (!strcmp(a, "pad+")) {
#if SDL_VERSION_ATLEAST(2, 24, 0)
        SDL_VirtualJoystickDesc d = { .version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION, .type = SDL_JOYSTICK_TYPE_GAMECONTROLLER, .naxes = 6, .nbuttons = 15,
                                      .button_mask = 0x7FFF, .axis_mask = 0x3F, .name = "Test pad", .Rumble = test_rumble };
        int index = SDL_JoystickAttachVirtualEx(&d);
        test_pad = SDL_JoystickOpen(index);
        if (!test_pad) printf("no virtual pad: %s\n", SDL_GetError());
        else { SDL_JoystickSetVirtualAxis(test_pad, 4, -32768); SDL_JoystickSetVirtualAxis(test_pad, 5, -32768); }
#else
        printf("%lu script: %s needs SDL 2.24\n", tick, a);
#endif
    } else if (!strcmp(a, "pad-") && test_pad) {
        SDL_JoystickID id = SDL_JoystickInstanceID(test_pad);
        for (int i = 0; i < SDL_NumJoysticks(); i++) if (SDL_JoystickGetDeviceInstanceID(i) == id) { SDL_JoystickDetachVirtual(i); break; }
        SDL_JoystickClose(test_pad);
        test_pad = NULL;
    } else if (!strncmp(a, "tap=", 4) && test_pad) {
        for (int down = 1; down >= 0; down--) { SDL_JoystickSetVirtualButton(test_pad, SDL_GameControllerGetButtonFromString(value), down); SDL_JoystickUpdate(); }
    } else if (!strncmp(a, "axis=", 5) && test_pad) {
        char *amount = strchr(value, ':');
        if (amount) { *amount++ = 0; SDL_JoystickSetVirtualAxis(test_pad, SDL_GameControllerGetAxisFromString(value), atoi(amount) * 327); }
    }
    else if (!strncmp(a, "mouse=", 6)) push_mouse(SDL_MOUSEMOTION, value, 0);
    else if (!strncmp(a, "click=", 6)) { push_mouse(SDL_MOUSEBUTTONDOWN, value, SDL_BUTTON_LEFT); push_mouse(SDL_MOUSEBUTTONUP, value, SDL_BUTTON_LEFT); }
    else if (!strncmp(a, "rightclick=", 11)) push_mouse(SDL_MOUSEBUTTONDOWN, value, SDL_BUTTON_RIGHT);
    else if (!strncmp(a, "wheel=", 6)) { SDL_Event e = { .type = SDL_MOUSEWHEEL }; e.wheel.preciseY = atof(value); SDL_PushEvent(&e); }
    else if (!strncmp(a, "shot=", 5)) snprintf(test_shot, sizeof test_shot, "%s", value);
    else if (!strncmp(a, "size=", 5)) { int w = 0, h = 0; sscanf(value, "%dx%d", &w, &h); SDL_SetWindowSize(window, w, h); }
    else if (!strncmp(a, "drop=", 5)) { SDL_Event e = { .type = SDL_DROPFILE }; e.drop.file = SDL_strdup(value); SDL_PushEvent(&e); }
    else if (!strcmp(a, "focus-")) push_window(SDL_WINDOWEVENT_FOCUS_LOST);
    else if (!strcmp(a, "focus+")) push_window(SDL_WINDOWEVENT_FOCUS_GAINED);
    else if (!strcmp(a, "minimise")) push_window(SDL_WINDOWEVENT_MINIMIZED);
    else if (!strcmp(a, "restore")) push_window(SDL_WINDOWEVENT_RESTORED);
    else if (!strcmp(a, "noaudio")) { SDL_Event e = { .type = SDL_AUDIODEVICEREMOVED }; e.adevice.which = audio; SDL_PushEvent(&e); }
    else if (!strcmp(a, "memory")) {
        u32 h = 0;
        for (int i = 0; i < 0x20000; i++) h = h * 31 + wram[i];
        printf("%lu memory: %08X, frame %lu, view %d, sound %s, clock %.4f\n", tick, (unsigned)h, host_yields, view_width, audio ? "on" : "off",
               SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency());
    }
    else if (!strcmp(a, "quit")) { SDL_Event e = { .type = SDL_QUIT }; SDL_PushEvent(&e); }
    else printf("%lu script: unknown action %s\n", tick, a);
}
static void script(void) {
    static const char *at;
    static bool begun;
    if (!begun) { at = getenv("UMI_ACTIONS"); begun = true; }
    for (int i = 0; i < 32; i++) {
        if (!releases[i].at || releases[i].at > tick) continue;
        if (releases[i].key) push_key(releases[i].key, false);
        else if (test_pad) SDL_JoystickSetVirtualButton(test_pad, releases[i].button, 0);
        releases[i].at = 0;
    }
    while (at && *at) {
        char *action, one[1200];
        unsigned long when = strtoul(at, &action, 10);
        if (*action != ':' || when > tick) break;
        size_t n = strcspn(++action, ",");
        snprintf(one, sizeof one, "%.*s", (int)n, action);
        at = action + n + (action[n] == ',');
        script_action(one);
    }
    fflush(stdout);
}

/* ================================================ start ================================================ */

static char trouble[1200];                             /* why there is no game yet, for the start screen */

static void unpacking(void) {                         /* some seconds on Windows, whose virus scanner looks at every file */
    static uint32_t last;
    static int files;
    char text[80];
    files++;
    if (last && SDL_GetTicks() - last < 60) return;
    last = SDL_GetTicks();
    ui_begin(renderer);
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    ui_text(0, ui_h / 2 - 24 * ui_unit, 19 * ui_unit, ui_w, UI_CENTRE, 0xFFF4F1E8, "Writing the game's files, only this once");
    snprintf(text, sizeof text, "%d", files);
    ui_text(0, ui_h / 2 + 6 * ui_unit, 15 * ui_unit, ui_w, UI_CENTRE, 0xFFA8B6C4, text);
    if (test_log && files == 1) printf("%lu writing the files\n", tick);
    take_test_shot();
    SDL_RenderPresent(renderer);
    SDL_PumpEvents();                                 /* the window lives; what comes is looked at afterwards */
}
static bool import_rom(const char *path) {
    size_t size;
    char *data = player_read(path, 8 << 20, &size);
    bool ok = false;
    if (!data) snprintf(trouble, sizeof trouble, "%s cannot be read.", path);
#ifdef SPC700_SOUND
    else if (size == sizeof rom) { host_load_image((const u8 *)data, size); ok = true; }     /* its sound program is not in the pak */
#endif
    else if (size >= 4 && (!memcmp(data, "PK\3\4", 4) || !memcmp(data, "7z\xBC\xAF", 4) || !memcmp(data, "Rar!", 4)))
        snprintf(trouble, sizeof trouble, "This is a packed archive. Please unpack it first and give me the .sfc or .smc file inside.");
    else if (assets_is_pak((const u8 *)data, size)) ok = assets_load(path, trouble, sizeof trouble);
    else if (!folder_ok) snprintf(trouble, sizeof trouble, "I need a folder to write in, but %s is not writable. Move the program to a folder of your own.", player_folder);
    else ok = assets_load_rom((const u8 *)data, size, trouble, sizeof trouble)
              && assets_unpack(trouble, sizeof trouble) && assets_read(trouble, sizeof trouble);
    free(data);
    return ok;
}
static bool imported;
static void try_rom(const char *path) { if (!imported) imported = import_rom(path); }

static bool load_files(void) {                        /* true = ready; false with `trouble` empty = there are none */
#ifdef SPC700_SOUND
    return false;                                     /* the reference build always wants the ROM */
#endif
    if (assets_there()) return assets_read(trouble, sizeof trouble);
    const char *folders[2] = { player_folder, program_folder };
    for (int i = 0; i < 2; i++) {                     /* the one file that versions before 2026-12-24 kept everything in */
        char path[1200];
        snprintf(path, sizeof path, "%sumihara.pak", folders[i]);
        if (!file_exists(path) || !assets_load(path, trouble, sizeof trouble)) continue;
        if (getenv("UMI_PAK") || !folder_ok) return true;
        if (!assets_unpack(trouble, sizeof trouble) || !assets_read(trouble, sizeof trouble)) return false;
        say("The game's pictures, sounds and stages are ordinary files now, in the folder \"assets\". umihara.pak is not needed any more.");
        return true;
    }
    return false;
}
static void get_the_game(const char *given) {
    if (given) imported = import_rom(given);
    else if (load_files()) return;
    else {
        char about_files[sizeof trouble];
        strcpy(about_files, trouble);
        files_find_roms(program_folder, try_rom);
        if (!imported) files_find_roms("", try_rom);
        if (!imported) strcpy(trouble, about_files);    /* some other game's ROM lying there is not the player's mistake */
    }
    while (!imported) {
        char path[1024];
        if (test_log && *trouble) printf("%lu trouble: %s\n", tick, trouble);
        if (!menu_start_screen(path, sizeof path, trouble)) leave(0);
        *trouble = 0;
        imported = import_rom(path);
    }
    say("Ready. The ROM is not needed any more: everything is in the folder \"assets\" now.");
}

static void show_failure(const char *text) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Umihara Kawase", text, window); }

static void notice(const char *text) { host_most_turns = HOST_MOST_TURNS; say("%s", text); }

static int command_line_tool(int argc, char **argv) {
    char err[512] = "";
    bool ok = false;
    if (!strcmp(argv[1], "--import") && argc == 4) {
        size_t size;
        char *data = player_read(argv[2], 8 << 20, &size);
        if (!data) snprintf(err, sizeof err, "%s cannot be read.", argv[2]);
        else ok = assets_import((const u8 *)data, size, argv[3], err, sizeof err);
        free(data);
    } else if (!strcmp(argv[1], "--export") && argc == 4) ok = assets_load(argv[2], err, sizeof err) && assets_export(argv[3], err, sizeof err);
    else if (!strcmp(argv[1], "--build") && argc == 4) ok = assets_build(argv[2], argv[3], err, sizeof err);
    else snprintf(err, sizeof err, "usage: umihara [ROM or umihara.pak] [--fullscreen] [--folder PATH]\n       umihara --import ROM PAK | --export PAK FOLDER | --build FOLDER PAK");
    fprintf(ok ? stdout : stderr, "%s\n", ok ? "done" : err);
    return !ok;
}

static bool open_window(void) {
    int w = settings.window_width, h = settings.window_height;
    SDL_Rect screen;
    if (SDL_GetDisplayUsableBounds(0, &screen)) screen = (SDL_Rect){ 0, 0, 1280, 720 };
    if (w < 256 || h < LINES || w > screen.w || h > screen.h) {
        int times = screen.h * 85 / 100 / LINES;
        times = times < 1 ? 1 : times;
        int view = setting_now(&settings.view);
        double shape = view == VIEW_16_9 ? 16.0 / 9 : view == VIEW_16_10 ? 16.0 / 10 : 0;
        for (;; times--) {
            h = LINES * times;
            w = lround(h * (shape ? video_width_for(shape, pixel_shape()) : 256.0) / LINES * pixel_shape());
            if (w <= screen.w || times == 1) break;
        }
    }
    window = SDL_CreateWindow("Umihara Kawase", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | (settings.fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    if (!window) return false;
    SDL_SetWindowMinimumSize(window, 299, 224);
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_TARGETTEXTURE);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE | SDL_RENDERER_TARGETTEXTURE);
    return renderer;
}

int main(int argc, char **argv) {
    const char *given = NULL, *folder = getenv("UMIHARA_FOLDER");
    bool fullscreen = false;
    test_log = getenv("UMI_LOG"); testing_fast = getenv("UMI_FAST");
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--folder") && i + 1 < argc) folder = argv[++i];
        else if (!strcmp(argv[i], "--fullscreen")) fullscreen = true;
        else if (argv[i][0] == '-') return command_line_tool(argc, argv);
        else given = argv[i];
    }
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");       /* buttons by position, whatever is printed on them */
#ifdef SDL_HINT_WINDOWS_DPI_AWARENESS                 /* SDL 2.24; the program's manifest asks for it too */
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
    SDL_SetHint(SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS, "0");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    host_message = show_failure;
    host_notice = notice;
    folder_ok = files_choose_folder(folder);

    settings_defaults();
    const char *ini = player_path("umihara.ini");
    bool ini_ok = settings_load(ini);
    settings_changed = !file_exists(ini);
    if (fullscreen) settings.fullscreen = 1;
    if (!open_window()) { show_failure(SDL_GetError()); return 1; }
    window_title();
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    look_at_display();
    if (!ini_ok) say("%s", settings_problem);
    else if (!folder_ok) say("Nothing can be saved, not writable: %s", player_folder);
    input_open_pads(program_folder, player_folder);
    bulk_file_hook = unpacking;
    get_the_game(given);

    window_setting_changed(NULL);
    settings_changed = !file_exists(ini);
    settings_write();
    sound_open();
    sram_load();
    enhanced_begin();
    char hint[160];
    if (input_pad_name(0)) snprintf(hint, sizeof hint, "Hold %s and %s for the menu, or press Esc", input_button_label(PAD_BUTTON(SDL_CONTROLLER_BUTTON_BACK), 0),
                                       input_button_label(PAD_BUTTON(SDL_CONTROLLER_BUTTON_START), 0));
    else strcpy(hint, "Esc: menu    F1: help");
    if (*window_message()) say_next(hint); else say("%s", hint);
    input_release_all();
    playing = true;
    view_update();
    ppu_fb = pixels;
    next_picture = SDL_GetPerformanceCounter();
    host_run();
    leave(0);
}
