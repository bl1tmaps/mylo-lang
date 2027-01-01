#ifndef MPLOT_H
#define MPLOT_H

// Mylo's plotting library. Figures, axes and the things drawn on them are kept here, in C, and
// drawn into RGB arrays. plot.mylo wraps this in its Figure type; see docs/plot.md.
//
// Arrays arrive as the pointers Mylo passes to C functions. The type and length are read from
// the header in front of them, so any numeric array works: f64[], i32[], u8[] or a plain list.

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#define MPLOT_EXPORT __declspec(dllexport)
#elif defined(__GNUC__)
#define MPLOT_EXPORT __attribute__((visibility("default")))
#else
#define MPLOT_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Results are intptr_t as Mylo reads the whole register. Unless noted: 1 for success, 0 for failure,
// with the reason printed and kept for mplot_error().

// Makes a figure and returns its id. The size is at 100% scale.
MPLOT_EXPORT intptr_t mplot_new(int width, int height);
MPLOT_EXPORT intptr_t mplot_close(int fig);

// Adds something to the current axes. What a, b, c and d hold depends on the kind; see add_artist().
MPLOT_EXPORT intptr_t mplot_add(int fig, const char* kind, const void* a, const void* b, const void* c,
                                const void* d, const char* format);

// Properties of the figure, its current axes, or the last thing added: see mplot.c.
MPLOT_EXPORT intptr_t mplot_set(int fig, const char* property, const void* values);
MPLOT_EXPORT intptr_t mplot_set_text(int fig, const char* property, const char* text);
// Copies a property into out and returns how many values it has, which may be more than fitted.
MPLOT_EXPORT intptr_t mplot_get(int fig, const char* property, void* out);
MPLOT_EXPORT const char* mplot_get_text(int fig, const char* property, int index);

// Draws into width * height * 3 bytes of RGB, scaled to fit.
MPLOT_EXPORT intptr_t mplot_render(int fig, void* rgb, int width, int height);
// Draws into a picture kept with the figure, for showing in a window, and returns its address.
MPLOT_EXPORT intptr_t mplot_draw(int fig, int width, int height);
MPLOT_EXPORT intptr_t mplot_next(int fig);   // The open figure after this one, or 0. Start with 0.
MPLOT_EXPORT intptr_t mplot_save(int fig, const char* path);
// Applies mouse and key input, as listed in plot_view.c. Returns 1 if the figure needs drawing again.
MPLOT_EXPORT intptr_t mplot_interact(int fig, const void* state);

// With MYLO_PLOT_HEADLESS set, draws the figure as show() would without a window, and returns 1.
// If it names a folder, the picture is saved there.
MPLOT_EXPORT intptr_t mplot_headless(int fig);
MPLOT_EXPORT const char* mplot_error(void);

// Fills out with exp, log, sin and so on of each value.
MPLOT_EXPORT intptr_t mplot_math(const char* function, const void* in, void* out);

// The functions above for another library, such as the Dear ImGui viewer, which must share these
// figures rather than link its own copy.
typedef struct {
    int version;
    int (*size)(int fig, int* width, int* height);
    int (*next)(int fig);   // The open figure after this one, or 0. Start with 0.
    int (*render_rgb)(int fig, unsigned char* rgb, int width, int height);
    int (*interact)(int fig, const double* state, int count);
    int (*set)(int fig, const char* property, const double* values, int count);
    int (*get)(int fig, const char* property, double* out, int capacity);
    int (*set_text)(int fig, const char* property, const char* text);
    const char* (*get_text)(int fig, const char* property, int index);
    int (*save)(int fig, const char* path);
} MplotApi;

#define MPLOT_API_VERSION 1
MPLOT_EXPORT intptr_t mplot_api(void);

// Indices into the state passed to mplot_interact. Positions are 0 to 1 across the figure.
enum { MPLOT_MOUSE_X, MPLOT_MOUSE_Y, MPLOT_LEFT, MPLOT_RIGHT, MPLOT_WHEEL, MPLOT_KEY, MPLOT_STATE_COUNT };
enum { MPLOT_KEY_NONE, MPLOT_KEY_HOME, MPLOT_KEY_GRID, MPLOT_KEY_IN, MPLOT_KEY_OUT, MPLOT_KEY_LEFT,
       MPLOT_KEY_RIGHT, MPLOT_KEY_UP, MPLOT_KEY_DOWN };

#ifdef __cplusplus
}
#endif
#endif
