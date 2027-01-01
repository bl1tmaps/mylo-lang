#ifndef PLOT_FIGURE_H
#define PLOT_FIGURE_H

// Figures hold axes, and axes hold artists: the lines, bars and surfaces drawn on them.

#include "mplot.h"
#include "plot_axis.h"
#include "plot_raster.h"

#define PI 3.14159265358979323846

typedef enum {
    ART_LINE, ART_SCATTER, ART_BAR, ART_AREA, ART_POLYGON, ART_STEM, ART_ERROR, ART_BOX, ART_PIE,
    ART_IMAGE, ART_HEAT, ART_CONTOUR, ART_CONTOURF, ART_QUIVER, ART_TEXT, ART_HLINE, ART_VLINE,
    // These make their axes 3D.
    ART_LINE3, ART_SCATTER3, ART_SURFACE, ART_TRIANGLES, ART_BAR3, ART_SEGMENTS3, ART_VOLUME, ART_TEXT3
} ArtKind;

typedef enum { SHADE_AUTO, SHADE_FACETED, SHADE_FLAT, SHADE_INTERP } Shading;

typedef struct {
    ArtKind kind;
    // What these hold depends on the kind; add_artist() says.
    double *x, *y, *z, *c;
    int nx, ny, nz, nc;
    int cols, rows, layers;      // The shape of grids, images and volumes.
    double param[6];

    Rgb color, edge;
    bool has_color, has_edge;    // Otherwise the next colour in the axes' order, or the colormap.
    double width, size, alpha;   // Sizes are in points.
    LineStyle style;
    char marker;                 // One of "o.x+*sd^v<>ph", or 0 for none.
    bool hollow;
    bool horizontal;             // Bars that run along x.
    bool wire;                   // A surface drawn as a mesh.
    bool lit;
    bool mip;                    // A volume showing the brightest value along each ray.
    Shading shading;
    char* label;                 // For the legend, or the text of a text artist.
    char** names;                // Pie slices.
    int names_n;
} Artist;

typedef struct {
    int rows, cols, first, last;   // The cells of the subplot grid it covers, from 0.
    bool is3d;
    Axis axis[3];
    char* title;
    char* axis_label[3];
    Artist** artists;
    int count, cap;
    int next_color;
    int boxes;                     // How many box plots, which sit at 1, 2, 3...
    bool grid, grid_set, minor_grid;
    bool off;                      // No axes, as for pies.
    bool equal;                    // One unit is as long on every axis.
    bool legend;
    int name_next;                 // Where the next name given to legend() goes.
    char legend_at[16];
    bool colorbar;
    char* colorbar_label;
    int colormap;
    bool fixed_clim;
    double clim_lo, clim_hi;
    double azimuth, elevation, zoom;

    // From the last draw, for the mouse: where the axes are, in pixels.
    double x0, y0, x1, y1;
    double bar_x;                  // The left of the colour bar.
    Axis bar;                      // Its scale.
    // From the start of panning or zooming, for the home key.
    bool moved;
    bool home_fixed[3][2];
    double home_lo[3], home_hi[3], home_azimuth, home_elevation, home_zoom;
} Axes;

typedef struct {
    int id;
    int width, height;
    char* name;
    char* title;
    Axes** axes;
    int count;
    Axes* current;
    Artist* last;          // What styling calls change.
    int last_count;        // How many artists the last call added, all at the end of the current axes.
    bool dark;
    double font;           // The size of tick labels; titles and axis labels follow it.
    int quality;           // 3D samples per pixel along each side, 1 to 4.
    bool dragging;         // Draws faster while the mouse is down.
    bool pressed;
    Axes* drag_axes;
    double drag_x, drag_y, from_x, from_y;
    unsigned char* picture;   // For mplot_draw().
    int picture_size;
    int drawn_w, drawn_h;  // The size it was last drawn at.
} Figure;

Figure* find_figure(int id);
Axes* current_axes(Figure* f);
void free_axes(Axes* a);

// Reports a mistake in the script: prints it, and keeps it for mplot_error(). Always returns 0.
int plot_fail(const char* format, ...);

// plot_data.c: reading Mylo's arrays, and turning each kind of plot into artists.
double* read_array(const void* data, int* n);   // A copy for the caller to free; NULL and 0 if empty.
bool write_array(void* data, int i, double v);
int array_length(const void* data);             // 0 if it isn't an array of numbers.
bool is_byte_array(const void* data);
int add_artist(Figure* f, const char* kind, const void* a, const void* b, const void* c, const void* d, const char* format);
void free_artist(Artist* a);
double percentile(const double* sorted, int n, double p);
typedef struct { double q1, median, q3, low, high; } BoxStats;
BoxStats box_stats(const double* sorted, int n);

// plot_color.c
bool parse_color(const char* text, Rgb* out);
// A MATLAB style string such as "r--o", or just a colour. Returns false if it isn't understood.
bool parse_format(const char* format, Artist* a);
Rgb series_color(int i);
int find_colormap(const char* name);
const char* colormap_name(int map);
int colormap_count(void);
Rgb colormap_at(int map, double t);
Rgb mix(Rgb a, Rgb b, double t);

// plot_draw.c
typedef struct { Rgb background, paper, ink, pane; } Theme;
Theme theme_of(const Figure* f);
bool draw_figure(Figure* f, unsigned char* rgb, int w, int h);
// Works out limits and ticks without drawing, so scripts can read them.
void layout_figure(Figure* f);
void relayout(Figure* f, int w, int h);   // For a picture of this size.
void data_range(Axes* a);
void color_range(const Axes* a, double* lo, double* hi);
void draw_marker(Canvas* c, char marker, double x, double y, double size, Rgb fill, Rgb edge, bool hollow, double alpha, double scale);
Rgb artist_color(const Artist* a);

int lower_bound(const double* v, int n, double at);   // The last i < n - 1 with v[i] <= at, for increasing v.
// Calls back with each segment of a contour line, in x and y.
typedef void (*SegmentFn)(void* to, Pt a, Pt b);
void contour_segments(const double* x, int cols, const double* y, int rows, const double* z, double level, SegmentFn fn, void* to);

// plot_view.c
int interact(Figure* f, const double* state, int n);

// plot_3d.c
void draw_axes3d(Canvas* c, Figure* f, Axes* a, double scale);
double axis3d_length(const Axes* a, int axis, double scale);

static inline double clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

#endif
