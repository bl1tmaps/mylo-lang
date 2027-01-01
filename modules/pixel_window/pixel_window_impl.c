#include <stdio.h>
#include <stdlib.h>

#define PIXEL_WINDOW_IMPLEMENTATION
#include "pixel_window.h"

#define TINY_DRAW_IMPLEMENTATION
#include "tiny_draw.h"

#define TINY_GLYPH_IMPLEMENTATION
#include "tiny_glyph.h"

#ifdef __cplusplus
extern "C" {
#endif

PW_EXPORT float pw_get_mouse_x(PixelWindow* win) {
    if (!win) return 0.0f;
    const PwInputState* in = pw_get_input(win);
    return in ? in->mouse_x : 0.0f;
}

PW_EXPORT float pw_get_mouse_y(PixelWindow* win) {
    if (!win) return 0.0f;
    const PwInputState* in = pw_get_input(win);
    return in ? in->mouse_y : 0.0f;
}

PW_EXPORT bool pw_is_mouse_down(PixelWindow* win, int button) {
    if (!win || button < 0 || button >= 3) return false;
    const PwInputState* in = pw_get_input(win);
    return in ? in->mouse_down[button] : false;
}

PW_EXPORT bool pw_is_mouse_pressed(PixelWindow* win, int button) {
    if (!win || button < 0 || button >= 3) return false;
    const PwInputState* in = pw_get_input(win);
    return in ? in->mouse_pressed[button] : false;
}

PW_EXPORT bool pw_is_key_down(PixelWindow* win, int key) {
    if (!win || key < 0 || key >= 512) return false;
    const PwInputState* in = pw_get_input(win);
    return in ? in->keys_down[key] : false;
}

PW_EXPORT bool pw_is_key_pressed(PixelWindow* win, int key) {
    if (!win || key < 0 || key >= 512) return false;
    const PwInputState* in = pw_get_input(win);
    return in ? in->keys_pressed[key] : false;
}

static PixelWindow* s_pw_window_table[64] = {0};

// For tests: MYLO_PW_FRAMES=100 runs a program for 100 frames without opening a window, and
// MYLO_PW_SAVE=frame.ppm then saves the last one.
static struct { bool on; int left, width, height; } s_headless;

static bool pw_start_headless(int width, int height) {
    const char* frames = getenv("MYLO_PW_FRAMES");
    if (!frames || !*frames) return false;
    s_headless.on = true;
    s_headless.left = atoi(frames);
    s_headless.width = width;
    s_headless.height = height;
    return true;
}

static void pw_save_frame(const uint8_t* rgb) {
    const char* path = getenv("MYLO_PW_SAVE");
    FILE* out = path && *path && rgb ? fopen(path, "wb") : NULL;
    if (!out) return;
    fprintf(out, "P6\n%d %d\n255\n", s_headless.width, s_headless.height);
    fwrite(rgb, 3, (size_t)s_headless.width * s_headless.height, out);
    fclose(out);
}

static PixelWindow* pw_resolve_handle(int handle) {
    if (s_headless.on) return NULL;
    if (handle > 0 && handle < 64 && s_pw_window_table[handle]) {
        return s_pw_window_table[handle];
    }
    return (PixelWindow*)(intptr_t)handle;
}

PW_EXPORT int pw_create_window_id(int width, int height, const char* title, bool resizable) {
    if (pw_start_headless(width, height)) return 1;
    PixelWindow* win = pw_create_window(width, height, title, resizable);
    if (!win) return 0;
    for (int i = 1; i < 64; i++) {
        if (!s_pw_window_table[i]) {
            s_pw_window_table[i] = win;
            return i;
        }
    }
    return 1;
}

PW_EXPORT bool pw_process_events_id(int handle) {
    if (s_headless.on) return s_headless.left-- > 0;
    PixelWindow* win = pw_resolve_handle(handle);
    return win ? pw_process_events(win) : false;
}

PW_EXPORT void pw_update_window_id(int handle, const uint8_t* rgb_buffer) {
    if (s_headless.on && s_headless.left == 0) pw_save_frame(rgb_buffer);
    PixelWindow* win = pw_resolve_handle(handle);
    if (win) pw_update_window(win, rgb_buffer);
}

// The same, from the address of a picture that C code keeps.
PW_EXPORT void pw_update_window_from(int handle, intptr_t pixels) {
    if (pixels) pw_update_window_id(handle, (const uint8_t*)pixels);
}

// The percentage to enlarge a window this size by to suit the display's scale and still fit the screen.
PW_EXPORT int pw_fit_percent(int width, int height) {
    float scale = 1.0f;
    int screen_w = 0, screen_h = 0;
    if (width < 1 || height < 1 || !pw_display(&scale, &screen_w, &screen_h)) return 100;
    if (scale < 1.0f) scale = 1.0f;
    // Some room is left for the title bar and panels.
    float fit_w = screen_w * 0.95f / width, fit_h = screen_h * 0.88f / height, fit = fit_w < fit_h ? fit_w : fit_h;
    return (int)((scale < fit ? scale : fit) * 100.0f);
}

PW_EXPORT void pw_destroy_window_id(int handle) {
    if (s_headless.on) return;
    if (handle > 0 && handle < 64 && s_pw_window_table[handle]) {
        pw_destroy_window(s_pw_window_table[handle]);
        s_pw_window_table[handle] = NULL;
        return;
    }
    if (handle) pw_destroy_window((PixelWindow*)(intptr_t)handle);
}

PW_EXPORT float pw_get_mouse_x_id(int handle) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_get_mouse_x(win);
}

PW_EXPORT float pw_get_mouse_y_id(int handle) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_get_mouse_y(win);
}

PW_EXPORT float pw_get_mouse_wheel_id(int handle) {
    PixelWindow* win = pw_resolve_handle(handle);
    return win ? pw_get_input(win)->mouse_wheel : 0.0f;
}

PW_EXPORT bool pw_is_mouse_down_id(int handle, int button) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_is_mouse_down(win, button);
}

PW_EXPORT bool pw_is_mouse_pressed_id(int handle, int button) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_is_mouse_pressed(win, button);
}

PW_EXPORT bool pw_is_key_down_id(int handle, int key) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_is_key_down(win, key);
}

PW_EXPORT bool pw_is_key_pressed_id(int handle, int key) {
    PixelWindow* win = pw_resolve_handle(handle);
    return pw_is_key_pressed(win, key);
}

PW_EXPORT void pw_clear_buffer(uint8_t* buffer, intptr_t width, intptr_t height, intptr_t r, intptr_t g, intptr_t b) {
    if (!buffer) return;
    int total = width * height;
    for (int i = 0; i < total; i++) {
        int idx = i * 3;
        buffer[idx + 0] = r;
        buffer[idx + 1] = g;
        buffer[idx + 2] = b;
    }
}

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

PW_EXPORT bool pw_load_image_info(const char* filename, int32_t* out_info) {
    if (!filename || !out_info) return false;
    int w = 0, h = 0, channels = 0;
    if (stbi_info(filename, &w, &h, &channels)) {
        out_info[0] = w;
        out_info[1] = h;
        out_info[2] = channels;
        return true;
    }
    return false;
}

PW_EXPORT bool pw_load_image_pixels_rgba(const char* filename, uint8_t* out_buffer) {
    if (!filename || !out_buffer) return false;
    int w = 0, h = 0, channels = 0;
    stbi_uc* data = stbi_load(filename, &w, &h, &channels, 4);
    if (!data) return false;
    memcpy(out_buffer, data, (size_t)w * h * 4);
    stbi_image_free(data);
    return true;
}

PW_EXPORT bool pw_load_image_pixels_rgb(const char* filename, uint8_t* out_buffer) {
    if (!filename || !out_buffer) return false;
    int w = 0, h = 0, channels = 0;
    stbi_uc* data = stbi_load(filename, &w, &h, &channels, 3);
    if (!data) return false;
    memcpy(out_buffer, data, (size_t)w * h * 3);
    stbi_image_free(data);
    return true;
}

#ifdef __cplusplus
}
#endif
