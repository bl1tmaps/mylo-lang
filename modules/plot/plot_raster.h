#ifndef PLOT_RASTER_H
#define PLOT_RASTER_H

// Antialiased drawing into an RGB array.

#include <stdbool.h>

typedef struct { unsigned char r, g, b; } Rgb;
typedef struct { double x, y; } Pt;
typedef struct { int x0, y0, x1, y1; } Clip;   // x1 and y1 are just outside.

typedef struct {
    unsigned char* rgb;
    int w, h;
    Clip clip;
    // Scratch space, kept between calls.
    unsigned char* mask;
    float* area;
    int area_size;
    Pt *pts, *tmp;
    int pts_cap, tmp_cap;
} Canvas;

typedef enum { LINE_NONE, LINE_SOLID, LINE_DASHED, LINE_DOTTED, LINE_DASHDOT } LineStyle;

bool canvas_init(Canvas* c, unsigned char* rgb, int w, int h);
void canvas_free(Canvas* c);
void canvas_clip(Canvas* c, double x0, double y0, double x1, double y1);
void canvas_unclip(Canvas* c);

void fill_rect(Canvas* c, double x0, double y0, double x1, double y1, Rgb color, double alpha);
// A one-colour rectangle snapped to whole pixels, for crisp axes and grid lines. Width is at least 1.
void fill_hline(Canvas* c, double x0, double x1, double y, double width, Rgb color, double alpha);
void fill_vline(Canvas* c, double x, double y0, double y1, double width, Rgb color, double alpha);
// Fills closed outlines. Holes run the other way round from the outline containing them.
void fill_path(Canvas* c, const Pt* pts, const int* counts, int contours, Rgb color, double alpha);
void fill_polygon(Canvas* c, const Pt* pts, int n, Rgb color, double alpha);
void fill_circle(Canvas* c, double x, double y, double radius, Rgb color, double alpha);
void stroke_circle(Canvas* c, double x, double y, double radius, double width, Rgb color, double alpha);
// A line through the points, broken wherever one isn't finite. scale sizes the dashes.
void stroke_line(Canvas* c, const Pt* pts, int n, double width, LineStyle style, double scale, Rgb color, double alpha);
// Separate segments, two points each, drawn as one so crossings don't show through.
void stroke_segments(Canvas* c, const Pt* pts, int segments, double width, Rgb color, double alpha);

// Text is UTF-8. anchor_x and anchor_y are 0 for the left or top of the text, 1 for the right or
// bottom; angle is in degrees, anticlockwise. Superscript digits are drawn from the normal ones.
double text_width(const char* text, double size);
void draw_text(Canvas* c, double x, double y, const char* text, double size, double angle, double anchor_x,
               double anchor_y, Rgb color);

bool write_png(const char* path, const unsigned char* rgb, int w, int h);

#endif
