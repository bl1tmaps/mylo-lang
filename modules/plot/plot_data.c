// Turns each kind of plot into the artists that draw it.

#include "plot_figure.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------
// Mylo's arrays
// ---------------------------------------------------------------------------

// The types an array's header can hold, and the header's size in doubles. They match src/defines.h,
// which isn't included so that this library builds without the rest of Mylo.
enum {
    MY_ARRAY = -1, MY_BYTES = -2, MY_I16 = -10, MY_I32 = -11, MY_I64 = -12, MY_F16 = -13, MY_F32 = -14,
    MY_BOOLS = -20, MY_BOOL = -21, MY_U8 = -30, MY_U16 = -31, MY_U32 = -32, MY_U64 = -33, MY_I8 = -34, MY_F64 = -35
};

// The number of elements, or -1 if this isn't an array of numbers.
static int array_header(const void* data, int* type) {
    if ((uintptr_t)data < 4096) return -1;   // What a null Mylo reference becomes.
    const double* head = (const double*)data - 2;
    if (!(head[1] >= 0) || head[1] > 1e9) return -1;
    *type = (int)head[0];
    bool known = *type == MY_ARRAY || *type == MY_BYTES || (*type <= MY_I16 && *type >= MY_F32) || *type == MY_BOOLS ||
                 *type == MY_BOOL || (*type <= MY_U8 && *type >= MY_F64);
    return known ? (int)head[1] : -1;
}

double* read_array(const void* data, int* n) {
    int type = 0, count = array_header(data, &type);
    *n = count > 0 ? count : 0;
    if (count <= 0) return NULL;
    double* out = malloc((size_t)count * sizeof(double));
    if (!out) { *n = 0; return NULL; }
#define COPY(T) for (int i = 0; i < count; i++) out[i] = (double)((const T*)data)[i]; break
    switch (type) {
        case MY_U8: case MY_BYTES: case MY_BOOL: case MY_BOOLS: COPY(uint8_t);
        case MY_I8: COPY(int8_t);
        case MY_U16: COPY(uint16_t);
        case MY_I16: case MY_F16: COPY(int16_t);   // Mylo keeps an f16 as a whole number.
        case MY_U32: COPY(uint32_t);
        case MY_I32: COPY(int32_t);
        case MY_U64: COPY(uint64_t);
        case MY_I64: COPY(int64_t);
        case MY_F32: COPY(float);
        default: memcpy(out, data, (size_t)count * sizeof(double));
    }
#undef COPY
    return out;
}

int array_length(const void* data) {
    int type, n = array_header(data, &type);
    return n > 0 ? n : 0;
}

bool is_byte_array(const void* data) {
    int type = 0;
    return array_header(data, &type) >= 0 && (type == MY_U8 || type == MY_BYTES);
}

// Writes to an array the script passed in to be filled. Only f64[] and plain lists can hold any value.
bool write_array(void* data, int i, double v) {
    int type = 0, n = array_header(data, &type);
    if (i < 0 || i >= n || (type != MY_F64 && type != MY_ARRAY)) return false;
    ((double*)data)[i] = v;
    return true;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void free_artist(Artist* a) {
    if (!a) return;
    free(a->x);
    free(a->y);
    free(a->z);
    free(a->c);
    free(a->label);
    for (int i = 0; i < a->names_n; i++) free(a->names[i]);
    free(a->names);
    free(a);
}

static Artist* new_artist(ArtKind kind) {
    Artist* a = calloc(1, sizeof(Artist));
    if (!a) return NULL;
    a->kind = kind;
    a->width = 1.5;
    a->size = 6;
    a->alpha = 1;
    a->style = LINE_SOLID;
    return a;
}

static bool attach(Figure* f, Artist* a) {
    Axes* ax = current_axes(f);
    if (ax->count == ax->cap) {
        int cap = ax->cap ? ax->cap * 2 : 8;
        Artist** grown = realloc(ax->artists, cap * sizeof(Artist*));
        if (!grown) { free_artist(a); return false; }
        ax->artists = grown;
        ax->cap = cap;
    }
    bool mapped = a->kind == ART_HEAT || a->kind == ART_IMAGE || a->kind == ART_SURFACE || a->kind == ART_VOLUME || a->kind == ART_PIE ||
                  a->kind == ART_CONTOUR || a->kind == ART_CONTOURF || a->kind == ART_SEGMENTS3 || a->nc > 0;
    bool plain = a->kind == ART_TEXT || a->kind == ART_TEXT3 || a->kind == ART_HLINE || a->kind == ART_VLINE || a->kind == ART_BOX;
    if (!a->has_color && !mapped && !plain) { a->color = series_color(ax->next_color++); a->has_color = true; }
    if (a->kind >= ART_LINE3) {
        if (!ax->is3d && !ax->grid_set) ax->grid = true;
        ax->is3d = true;
    }
    ax->artists[ax->count++] = a;
    f->last = a;
    f->last_count++;
    return true;
}

static double* counting(int n, double from) {
    double* out = malloc((n ? n : 1) * sizeof(double));
    for (int i = 0; out && i < n; i++) out[i] = from + i;
    return out;
}

static double* filled(int n, double v) {
    double* out = malloc((n ? n : 1) * sizeof(double));
    for (int i = 0; out && i < n; i++) out[i] = v;
    return out;
}

static double* copy_of(const double* v, int n) {
    double* out = malloc((n ? n : 1) * sizeof(double));
    if (out && n) memcpy(out, v, n * sizeof(double));
    return out;
}

static int by_value(const void* a, const void* b) {
    double x = *(const double*)a, y = *(const double*)b;
    return (x > y) - (x < y);
}

static int drop_missing(double* v, int n) {
    int m = 0;
    for (int i = 0; i < n; i++) if (isfinite(v[i])) v[m++] = v[i];
    return m;
}

static void span(const double* v, int n, double* lo, double* hi) {
    *lo = INFINITY;
    *hi = -INFINITY;
    for (int i = 0; i < n; i++) if (isfinite(v[i])) { *lo = fmin(*lo, v[i]); *hi = fmax(*hi, v[i]); }
}

// The sample at p (0 to 1) of sorted values, as MATLAB's prctile: the i-th of n is at (i - 0.5) / n.
double percentile(const double* v, int n, double p) {
    if (n == 0) return NAN;
    double at = p * n - 0.5;
    if (at <= 0) return v[0];
    if (at >= n - 1) return v[n - 1];
    int i = (int)at;
    return v[i] + (v[i + 1] - v[i]) * (at - i);
}

BoxStats box_stats(const double* v, int n) {
    BoxStats s = {percentile(v, n, 0.25), percentile(v, n, 0.5), percentile(v, n, 0.75), 0, 0};
    double reach = 1.5 * (s.q3 - s.q1);
    s.low = s.q1;
    s.high = s.q3;
    for (int i = 0; i < n; i++) if (v[i] >= s.q1 - reach) { s.low = fmin(v[i], s.q1); break; }
    for (int i = n - 1; i >= 0; i--) if (v[i] <= s.q3 + reach) { s.high = fmax(v[i], s.q3); break; }
    return s;
}

static bool increasing(const double* v, int n) {
    for (int i = 1; i < n; i++) if (!(v[i] > v[i - 1])) return false;
    return true;
}

// ---------------------------------------------------------------------------
// The kinds of plot
// ---------------------------------------------------------------------------

typedef struct { double *a, *b, *c, *d; int na, nb, nc, nd; const char* format; } Input;
#define TAKE(field) (taken = in->field, in->field = NULL, taken)

// Gives y an x of 1, 2, 3... if the script left it empty.
static bool xy(Input* in, const char* kind) {
    if (in->nb == 0) return plot_fail("%s: there are no y values", kind);
    if (in->na == 0) { free(in->a); in->a = counting(in->nb, 1); in->na = in->nb; }
    if (in->na != in->nb) return plot_fail("%s: x has %d values but y has %d", kind, in->na, in->nb);
    return true;
}

static int add_line(Figure* f, Input* in, const char* kind, ArtKind art) {
    double* taken;
    if (!xy(in, kind)) return 0;
    Artist* a = new_artist(art);
    if (art == ART_STEM) { a->marker = 'o'; a->hollow = true; a->width = 1; }
    if (art == ART_AREA) { a->alpha = 0.6; a->width = 1; }
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("%s: '%s' isn't a line style or colour", kind, in->format); }
    if (art == ART_STEM) a->style = LINE_SOLID;
    a->nx = a->ny = in->nb;
    a->x = TAKE(a);
    a->y = TAKE(b);
    if (art == ART_AREA) {
        // The other side of the area: zero, or c.
        if (in->nc > 1 && in->nc != a->nx) { free_artist(a); return plot_fail("%s: x has %d values but the second edge has %d", kind, in->nb, in->nc); }
        a->nz = a->nx;
        a->z = in->nc > 1 ? TAKE(c) : filled(a->nx, in->nc ? in->c[0] : 0);
        a->param[0] = in->nc > 1;
    }
    if (art == ART_ERROR) {
        if (in->nc != a->nx && in->nc != 1) { free_artist(a); return plot_fail("%s: there are %d points but %d error values", kind, in->nb, in->nc); }
        if (in->nd && in->nd != a->nx && in->nd != 1) { free_artist(a); return plot_fail("%s: there are %d points but %d upper error values", kind, in->nb, in->nd); }
        a->nz = a->nc = a->nx;
        a->z = in->nc == a->nx ? TAKE(c) : filled(a->nx, in->c[0]);
        a->c = in->nd == 0 ? copy_of(a->z, a->nx) : in->nd == a->nx ? TAKE(d) : filled(a->nx, in->d[0]);
        if (!a->has_color) { a->color = series_color(current_axes(f)->next_color++); a->has_color = true; }
    }
    return attach(f, a);
}

static int add_stairs(Figure* f, Input* in) {
    if (!xy(in, "stairs")) return 0;
    Artist* a = new_artist(ART_LINE);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("stairs: '%s' isn't a line style or colour", in->format); }
    int n = in->nb;
    a->nx = a->ny = 2 * n - 1;
    a->x = malloc(a->nx * sizeof(double));
    a->y = malloc(a->nx * sizeof(double));
    for (int i = 0; i < n; i++) {
        a->x[2 * i] = in->a[i];
        a->y[2 * i] = in->b[i];
        if (i + 1 < n) { a->x[2 * i + 1] = in->a[i + 1]; a->y[2 * i + 1] = in->b[i]; }
    }
    return attach(f, a);
}

// scatter: x, y, sizes, colours. scatter3: x, y, z, colours.
static int add_scatter(Figure* f, Input* in, bool is3d) {
    double* taken;
    const char* kind = is3d ? "scatter3" : "scatter";
    if (!xy(in, kind)) return 0;
    int n = in->nb;
    if (is3d && in->nc != n) return plot_fail("scatter3: x has %d values but z has %d", n, in->nc);
    if (!is3d && in->nc > 1 && in->nc != n) return plot_fail("scatter: there are %d points but %d sizes", n, in->nc);
    if (in->nd && in->nd != n) return plot_fail("%s: there are %d points but %d colour values", kind, n, in->nd);
    Artist* a = new_artist(is3d ? ART_SCATTER3 : ART_SCATTER);
    a->style = LINE_NONE;
    a->marker = 'o';
    a->width = 0.75;
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("%s: '%s' isn't a marker or colour", kind, in->format); }
    a->style = LINE_NONE;
    a->nx = a->ny = n;
    a->x = TAKE(a);
    a->y = TAKE(b);
    a->nc = in->nd;
    a->c = TAKE(d);
    if (is3d) { a->nz = n; a->z = TAKE(c); }
    else if (in->nc == 1) a->size = in->c[0];
    else { a->nz = in->nc; a->z = TAKE(c); }
    return attach(f, a);
}

// Bars keep their centres in x, tops in y, bases in z and widths in c.
static Artist* bar_artist(int n, bool horizontal) {
    Artist* a = new_artist(ART_BAR);
    a->horizontal = horizontal;
    a->width = 0.75;
    a->nx = a->ny = a->nz = n;
    a->x = malloc(n * sizeof(double));
    a->y = malloc(n * sizeof(double));
    a->z = filled(n, 0);
    a->c = filled(n, 0.8);
    return a;
}

static double smallest_gap(const double* x, int n) {
    double* s = copy_of(x, n);
    qsort(s, n, sizeof(double), by_value);
    double gap = INFINITY;
    for (int i = 1; i < n; i++) if (s[i] > s[i - 1]) gap = fmin(gap, s[i] - s[i - 1]);
    free(s);
    return isfinite(gap) ? gap : 1;
}

// x positions, heights (a row for each position, a column for each series), and the number of series.
static int add_bars(Figure* f, Input* in, bool horizontal, bool stacked) {
    int series = in->nc ? (int)in->c[0] : 1;
    if (in->nb == 0) return plot_fail("bar: there are no heights");
    if (series < 1 || in->nb % series) return plot_fail("bar: %d heights don't divide into %d series", in->nb, series);
    int groups = in->nb / series;
    if (in->na == 0) { free(in->a); in->a = counting(groups, 1); in->na = groups; }
    if (in->na != groups) return plot_fail("bar: x has %d values but there are %d bars in each series", in->na, groups);
    double gap = smallest_gap(in->a, groups), width = 0.8 * gap;
    double *up = filled(groups, 0), *down = filled(groups, 0);
    int ok = 1;
    for (int s = 0; s < series && ok; s++) {
        Artist* a = bar_artist(groups, horizontal);
        if (!parse_format(in->format, a)) { free_artist(a); ok = plot_fail("bar: '%s' isn't a colour", in->format); break; }
        for (int g = 0; g < groups; g++) {
            double h = in->b[g * series + s];
            a->x[g] = in->a[g];
            a->c[g] = width;
            if (stacked) {
                double* base = h < 0 ? &down[g] : &up[g];   // Negative parts stack downwards.
                a->z[g] = *base;
                if (isfinite(h)) *base += h;
                a->y[g] = a->z[g] + h;
            } else {
                a->c[g] = width / series;
                a->x[g] += (s - (series - 1) / 2.0) * a->c[g];
                a->y[g] = h;
            }
        }
        a->param[0] = gap;
        // For changing the width later: how many bars share each place, and where this one sits.
        a->param[2] = stacked ? 1 : series;
        a->param[3] = stacked ? 0 : s - (series - 1) / 2.0;
        ok = attach(f, a);
    }
    free(up);
    free(down);
    if (!ok) return 0;
    Axis* axis = &current_axes(f)->axis[horizontal ? 1 : 0];
    free(axis->categories);
    axis->categories = copy_of(in->a, groups);
    qsort(axis->categories, groups, sizeof(double), by_value);
    axis->categories_n = groups;
    return 1;
}

// Values, and optionally a number of bins or the edges between them.
static int add_hist(Figure* f, Input* in) {
    int n = drop_missing(in->a, in->na);
    if (n == 0) return plot_fail("hist: there are no values");
    double lo, hi, *edges = NULL;
    span(in->a, n, &lo, &hi);
    int bins;
    if (in->nc > 1) {
        bins = in->nc - 1;
        if (!increasing(in->c, in->nc)) return plot_fail("hist: the bin edges must increase");
        edges = copy_of(in->c, in->nc);
    } else if (in->nc == 1) {
        bins = (int)clamp(in->c[0], 1, 10000);
        if (hi == lo) { lo -= 0.5; hi += 0.5; }
        edges = malloc((bins + 1) * sizeof(double));
        for (int i = 0; i <= bins; i++) edges[i] = lo + (hi - lo) * i / bins;
    } else {
        // Scott's rule, rounded to a step the axis would use, so bins line up with its ticks.
        double mean = 0, var = 0;
        for (int i = 0; i < n; i++) mean += in->a[i] / n;
        for (int i = 0; i < n; i++) var += (in->a[i] - mean) * (in->a[i] - mean) / n;
        double width = 3.5 * sqrt(var) / cbrt(n);
        if (!(width > 0)) width = 1;
        double step = nice_step(width * 0.99, 1);
        if (nice_step(width * 0.5, 1) * 1.4 > width) step = nice_step(width * 0.5, 1);
        while ((hi - lo) / step > 2000) step *= 10;
        double first = floor(lo / step + 1e-9);
        bins = (int)(floor(hi / step + 1e-9) - first) + 1;
        edges = malloc((bins + 1) * sizeof(double));
        for (int i = 0; i <= bins; i++) edges[i] = (first + i) * step;
        if (bins > 1 && hi <= edges[bins - 1]) bins--;   // The last bin includes its upper edge.
    }
    Artist* a = bar_artist(bins, false);
    if (!parse_format(in->format, a)) { free_artist(a); free(edges); return plot_fail("hist: '%s' isn't a colour", in->format); }
    for (int i = 0; i < bins; i++) {
        a->x[i] = (edges[i] + edges[i + 1]) / 2;
        a->c[i] = edges[i + 1] - edges[i];
        a->y[i] = 0;
    }
    for (int i = 0; i < n; i++) {
        double v = in->a[i];
        if (v < edges[0] || v > edges[bins]) continue;
        int l = 0, r = bins - 1;
        while (l < r) { int m = (l + r + 1) / 2; if (edges[m] <= v) l = m; else r = m - 1; }
        a->y[l]++;
    }
    a->param[1] = 1;   // Bars that touch, with edges drawn between them.
    current_axes(f)->axis[1].whole = true;
    free(edges);
    return attach(f, a);
}

static int add_box(Figure* f, double* values, int n, double at, const char* name) {
    n = drop_missing(values, n);
    if (n == 0) { free(values); return plot_fail("boxplot: there are no values"); }
    qsort(values, n, sizeof(double), by_value);
    Artist* a = new_artist(ART_BOX);
    a->width = 1;
    a->y = values;
    a->ny = n;
    a->param[0] = at;
    if (!attach(f, a)) return 0;
    Axis* axis = &current_axes(f)->axis[0];
    int k = axis->categories_n;
    axis->categories = realloc(axis->categories, (k + 1) * sizeof(double));
    axis->category_labels = realloc(axis->category_labels, (k + 1) * sizeof(char*));
    axis->categories[k] = at;
    char number[32];
    snprintf(number, sizeof(number), "%g", at);
    const char* text = name && name[0] ? name : number;
    axis->category_labels[k] = malloc(strlen(text) + 1);
    strcpy(axis->category_labels[k], text);
    axis->categories_n = k + 1;
    return 1;
}

// One box at the next position, or with group numbers in b, one for each.
static int add_boxes(Figure* f, Input* in) {
    double* taken;
    Axes* ax = current_axes(f);
    if (in->nb == 0) return add_box(f, TAKE(a), in->na, ++ax->boxes, in->format);
    if (in->na != in->nb) return plot_fail("boxplot: there are %d values but %d group numbers", in->na, in->nb);
    double* groups = copy_of(in->b, in->nb);
    int ok = 1;
    qsort(groups, in->nb, sizeof(double), by_value);
    for (int i = 0; i < in->nb && ok; i++) {
        if (i && groups[i] == groups[i - 1]) continue;
        double* values = malloc(in->na * sizeof(double));
        int n = 0;
        for (int k = 0; k < in->na; k++) if (in->b[k] == groups[i]) values[n++] = in->a[k];
        char name[32];
        snprintf(name, sizeof(name), "%g", groups[i]);
        ok = add_box(f, values, n, ++ax->boxes, name);
    }
    free(groups);
    return ok;
}

static int add_pie(Figure* f, Input* in) {
    double* taken;
    double total = 0;
    for (int i = 0; i < in->na; i++) {
        if (!(in->a[i] >= 0)) return plot_fail("pie: values can't be negative");
        total += in->a[i];
    }
    if (!(total > 0)) return plot_fail("pie: the values must add up to more than zero");
    Artist* a = new_artist(ART_PIE);
    a->nx = in->na;
    a->x = TAKE(a);
    Axes* ax = current_axes(f);
    ax->off = ax->equal = true;
    return attach(f, a);
}

static bool shape(Input* in, const char* kind, int channels, int* rows, int* cols) {
    if (in->nb < 2) return plot_fail("%s: give the number of rows and columns", kind);
    *rows = (int)in->b[0];
    *cols = (int)in->b[1];
    if (*rows < 1 || *cols < 1 || (double)*rows * *cols * channels != in->na)
        return plot_fail("%s: %d values don't make %d rows of %d columns%s", kind, in->na, *rows, *cols, channels == 3 ? " of red, green and blue" : "");
    return true;
}

// A matrix or RGB picture, [rows, columns], and optionally the x and y of its first and last cells.
static int add_image(Figure* f, Input* in, bool rgb) {
    double* taken;
    const char* kind = rgb ? "imshow" : "imagesc";
    int rows, cols;
    if (!shape(in, kind, rgb ? 3 : 1, &rows, &cols)) return 0;
    if ((in->nc && in->nc != 2) || (in->nd && in->nd != 2)) return plot_fail("%s: extents are two numbers, the first and last positions", kind);
    Artist* a = new_artist(rgb ? ART_IMAGE : ART_HEAT);
    a->rows = rows;
    a->cols = cols;
    a->nz = in->na;
    a->z = TAKE(a);
    a->param[0] = in->nc ? in->c[0] : 1;
    a->param[1] = in->nc ? in->c[1] : cols;
    a->param[2] = in->nd ? in->d[0] : 1;
    a->param[3] = in->nd ? in->d[1] : rows;
    Axes* ax = current_axes(f);
    for (int i = 0; i < 2; i++) if (ax->axis[i].mode == LIMITS_TICKS) ax->axis[i].mode = LIMITS_TIGHT;
    if (!in->nc) ax->axis[0].whole = true;
    if (!in->nd) ax->axis[1].whole = ax->axis[1].reversed = true;   // Row one at the top, as a matrix is written.
    if (rgb) ax->equal = true;
    return attach(f, a);
}

// Checks a grid: x for each column, y for each row, and z for every point, a row at a time.
static bool grid(Input* in, const char* kind) {
    if (in->nc == 0) return plot_fail("%s: there are no z values", kind);
    if (in->na < 2 || in->nb < 2) return plot_fail("%s: x and y need at least two values each", kind);
    if ((double)in->na * in->nb != in->nc)
        return plot_fail("%s: z has %d values, but %d x by %d y needs %d", kind, in->nc, in->na, in->nb, in->na * in->nb);
    return true;
}

// Contour levels: the ones given, or that many, at round values.
static double* choose_levels(const double* z, int nz, const double* given, int* n) {
    if (*n > 1) { double* out = copy_of(given, *n); qsort(out, *n, sizeof(double), by_value); return out; }
    int want = *n == 1 ? (int)clamp(given[0], 1, 200) : 8;
    double lo, hi;
    span(z, nz, &lo, &hi);
    if (!(hi > lo)) { *n = 0; return NULL; }
    double step = nice_step(hi - lo, want + 1), first = floor(lo / step + 1e-9) + 1;
    double* out = malloc((want + 3) * sizeof(double));
    int m = 0;
    for (double k = first; k * step < hi - step * 1e-9 && m < want + 3; k++) out[m++] = k == 0 ? 0 : k * step;
    *n = m;
    return out;
}

static int add_contour(Figure* f, Input* in, const char* kind, bool fill) {
    double* taken;
    if (!grid(in, kind)) return 0;
    if (!increasing(in->a, in->na) || !increasing(in->b, in->nb)) return plot_fail("%s: x and y must increase", kind);
    Artist* a = new_artist(fill ? ART_CONTOURF : ART_CONTOUR);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("%s: '%s' isn't a line style or colour", kind, in->format); }
    a->width = fill ? 0.75 : 1.25;
    a->cols = a->nx = in->na;
    a->rows = a->ny = in->nb;
    a->nz = in->nc;
    a->nc = in->nd;
    a->c = choose_levels(in->c, in->nc, in->d, &a->nc);
    a->x = TAKE(a);
    a->y = TAKE(b);
    a->z = TAKE(c);
    Axes* ax = current_axes(f);
    for (int i = 0; i < 2; i++) if (ax->axis[i].mode == LIMITS_TICKS) ax->axis[i].mode = LIMITS_TIGHT;
    return attach(f, a);
}

static int add_quiver(Figure* f, Input* in) {
    double* taken;
    int n = in->na;
    if (n == 0 || in->nb != n || in->nc != n || in->nd != n)
        return plot_fail("quiver: x, y, u and v need the same number of values, not %d, %d, %d and %d", in->na, in->nb, in->nc, in->nd);
    Artist* a = new_artist(ART_QUIVER);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("quiver: '%s' isn't a colour", in->format); }
    if (!a->has_color) { a->color = series_color(current_axes(f)->next_color++); a->has_color = true; }
    a->width = 1.1;
    a->nx = a->ny = a->nz = a->nc = n;
    a->x = TAKE(a);
    a->y = TAKE(b);
    a->z = TAKE(c);
    a->c = TAKE(d);
    // Arrows are scaled so the longest just reaches its neighbour.
    double longest = 0, x0, x1, y0, y1;
    for (int i = 0; i < n; i++) if (isfinite(a->z[i]) && isfinite(a->c[i])) longest = fmax(longest, hypot(a->z[i], a->c[i]));
    span(a->x, n, &x0, &x1);
    span(a->y, n, &y0, &y1);
    double spacing = n > 1 ? fmax(x1 - x0, y1 - y0) / fmax(sqrt(n) - 1, 1) : 1;
    a->param[0] = longest > 0 && spacing > 0 ? 0.9 * spacing / longest : 1;
    return attach(f, a);
}

static int add_polygon(Figure* f, Input* in) {
    double* taken;
    if (in->na < 3 || in->na != in->nb) return plot_fail("fill: a shape needs at least three points, with an x and y for each");
    Artist* a = new_artist(ART_POLYGON);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("fill: '%s' isn't a colour", in->format); }
    a->nx = a->ny = in->na;
    a->x = TAKE(a);
    a->y = TAKE(b);
    a->width = 1;
    return attach(f, a);
}

static int add_rule(Figure* f, Input* in, ArtKind kind) {
    double* taken;
    const char* name = kind == ART_HLINE ? "hline" : "vline";
    if (in->na == 0) return plot_fail("%s: give at least one position", name);
    Artist* a = new_artist(kind);
    a->width = 1;
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("%s: '%s' isn't a line style or colour", name, in->format); }
    a->nx = in->na;
    a->x = TAKE(a);
    return attach(f, a);
}

static int add_text(Figure* f, Input* in, bool is3d) {
    double* taken;
    if (in->na != (is3d ? 3 : 2)) return plot_fail("text: give a position");
    Artist* a = new_artist(is3d ? ART_TEXT3 : ART_TEXT);
    a->nx = in->na;
    a->x = TAKE(a);
    a->size = 12;
    a->label = malloc(strlen(in->format) + 1);
    strcpy(a->label, in->format);
    return attach(f, a);
}

static int add_line3(Figure* f, Input* in) {
    double* taken;
    if (in->nc == 0 || in->na != in->nc || in->nb != in->nc)
        return plot_fail("plot3: x, y and z need the same number of values, not %d, %d and %d", in->na, in->nb, in->nc);
    Artist* a = new_artist(ART_LINE3);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("plot3: '%s' isn't a line style or colour", in->format); }
    a->nx = a->ny = a->nz = in->nc;
    a->x = TAKE(a);
    a->y = TAKE(b);
    a->z = TAKE(c);
    return attach(f, a);
}

// Surfaces keep the x, y and z of every point, and in c the values their colours show.
static int add_surface(Figure* f, Input* in, const char* kind) {
    double* taken;
    bool full = strcmp(kind, "surface") == 0;   // Every point's x and y given, with [rows, columns] in d.
    int rows, cols;
    if (full) {
        if (in->nd != 2) return plot_fail("surface: give the number of rows and columns");
        rows = (int)in->d[0];
        cols = (int)in->d[1];
        if (rows < 2 || cols < 2) return plot_fail("surface: it needs at least two rows and two columns");
        if ((double)rows * cols != in->nc || in->na != in->nc || in->nb != in->nc)
            return plot_fail("surface: %d rows of %d columns needs %d of each of x, y and z, not %d, %d and %d", rows, cols, rows * cols, in->na, in->nb, in->nc);
    } else {
        if (!grid(in, kind)) return 0;
        rows = in->nb;
        cols = in->na;
        if (in->nd && in->nd != in->nc) return plot_fail("%s: there are %d points but %d colour values", kind, in->nc, in->nd);
    }
    Artist* a = new_artist(ART_SURFACE);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("%s: '%s' isn't a colour", kind, in->format); }
    a->width = 0.5;
    a->wire = strcmp(kind, "mesh") == 0;
    if (a->wire) a->width = 1;
    a->rows = rows;
    a->cols = cols;
    a->nx = a->ny = a->nz = a->nc = in->nc;
    if (full) {
        a->x = TAKE(a);
        a->y = TAKE(b);
    } else {
        a->x = malloc(a->nz * sizeof(double));
        a->y = malloc(a->nz * sizeof(double));
        for (int i = 0; i < a->nz; i++) { a->x[i] = in->a[i % cols]; a->y[i] = in->b[i / cols]; }
    }
    a->z = TAKE(c);
    a->c = !full && in->nd ? TAKE(d) : copy_of(a->z, a->nz);
    return attach(f, a);
}

static int add_bar3(Figure* f, Input* in) {
    double* taken;
    int rows, cols;
    if (!shape(in, "bar3", 1, &rows, &cols)) return 0;
    Artist* a = new_artist(ART_BAR3);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("bar3: '%s' isn't a colour", in->format); }
    a->lit = true;
    a->width = 0.5;
    a->rows = rows;
    a->cols = cols;
    a->nz = in->na;
    a->z = TAKE(a);
    a->param[0] = 0.7;
    if (!a->has_color) { a->nc = a->nz; a->c = copy_of(a->z, a->nz); }
    Axes* ax = current_axes(f);
    for (int i = 0; i < 2; i++) {
        int n = i ? rows : cols;
        free(ax->axis[i].categories);
        ax->axis[i].categories = counting(n, 1);
        ax->axis[i].categories_n = n;
    }
    return attach(f, a);
}

// ---------------------------------------------------------------------------
// Contour lines at a height, and volumes
// ---------------------------------------------------------------------------

typedef struct { Artist* a; double level; int cap; } Lines;

static void add_segment3(void* to, Pt p, Pt q) {
    Lines* l = to;
    Artist* a = l->a;
    if (a->nx + 2 > l->cap) {
        l->cap = l->cap ? l->cap * 2 : 1024;
        a->x = realloc(a->x, l->cap * sizeof(double));
        a->y = realloc(a->y, l->cap * sizeof(double));
        a->z = realloc(a->z, l->cap * sizeof(double));
    }
    for (int i = 0; i < 2; i++) { a->x[a->nx] = i ? q.x : p.x; a->y[a->nx] = i ? q.y : p.y; a->z[a->nx++] = l->level; }
}

static int add_contour3(Figure* f, Input* in) {
    if (!grid(in, "contour3")) return 0;
    Artist* a = new_artist(ART_SEGMENTS3);
    if (!parse_format(in->format, a)) { free_artist(a); return plot_fail("contour3: '%s' isn't a colour", in->format); }
    int n = in->nd;
    double* levels = choose_levels(in->c, in->nc, in->d, &n);
    Lines lines = {a, 0, 0};
    for (int k = 0; k < n; k++) {
        lines.level = levels[k];
        contour_segments(in->a, in->na, in->b, in->nb, in->c, levels[k], add_segment3, &lines);
    }
    free(levels);
    a->ny = a->nz = a->nx;
    if (a->nx == 0) { free_artist(a); return plot_fail("contour3: no levels cross the surface"); }
    return attach(f, a);
}

// Volumes are [nx, ny, nz] values with x changing fastest, filling 1 to n on each axis.
static bool volume_shape(Input* in, const char* kind, int* n) {
    if (in->nb != 3) return plot_fail("%s: give the size as [nx, ny, nz]", kind);
    for (int i = 0; i < 3; i++) n[i] = (int)in->b[i];
    if (n[0] < 2 || n[1] < 2 || n[2] < 2) return plot_fail("%s: a volume needs at least two values each way", kind);
    if ((double)n[0] * n[1] * n[2] != in->na) return plot_fail("%s: %d values don't fill %d x %d x %d", kind, in->na, n[0], n[1], n[2]);
    return true;
}

// Volumes fill their axes, which count voxels.
static int attach_volume(Figure* f, Artist* a) {
    Axes* ax = current_axes(f);
    for (int i = 0; i < 3; i++) {
        ax->axis[i].whole = true;
        if (ax->axis[i].mode == LIMITS_TICKS) ax->axis[i].mode = LIMITS_TIGHT;
    }
    return attach(f, a);
}

static int add_volume(Figure* f, Input* in) {
    double* taken;
    int n[3];
    if (!volume_shape(in, "volshow", n)) return 0;
    Artist* a = new_artist(ART_VOLUME);
    a->cols = n[0];
    a->rows = n[1];
    a->layers = n[2];
    a->nc = in->na;
    a->c = TAKE(a);
    a->param[0] = 1;     // Opacity.
    a->param[1] = 0;     // Values below this fraction of the colour range are clear.
    return attach_volume(f, a);
}

// Planes through a volume, coloured by its values.
static int add_slices(Figure* f, Input* in, int axis) {
    int n[3];
    if (!volume_shape(in, "slice", n)) return 0;
    for (int k = 0; k < in->nc; k++) {
        double at = in->c[k];
        if (at < 1 || at > n[axis]) return plot_fail("slice: %g is outside the volume, which runs from 1 to %d", at, n[axis]);
        int u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
        Artist* a = new_artist(ART_SURFACE);
        a->shading = SHADE_INTERP;
        a->cols = n[u];
        a->rows = n[v];
        a->nx = a->ny = a->nz = a->nc = n[u] * n[v];
        double** p[3] = {&a->x, &a->y, &a->z};
        for (int i = 0; i < 3; i++) *p[i] = malloc(a->nc * sizeof(double));
        a->c = malloc(a->nc * sizeof(double));
        int below = (int)fmin(floor(at) - 1, n[axis] - 2);
        double t = at - 1 - below;
        int stride[3] = {1, n[0], n[0] * n[1]};
        for (int j = 0; j < a->rows; j++) for (int i = 0; i < a->cols; i++) {
            int o = j * a->cols + i, from = i * stride[u] + j * stride[v] + below * stride[axis];
            (*p[u])[o] = i + 1;
            (*p[v])[o] = j + 1;
            (*p[axis])[o] = at;
            a->c[o] = in->a[from] * (1 - t) + in->a[from + stride[axis]] * t;
        }
        // Slices cover the whole volume only together, so each keeps its size for the axes.
        for (int i = 0; i < 3; i++) a->param[i] = n[i];
        if (!attach_volume(f, a)) return 0;
    }
    return 1;
}

typedef struct { double* v; double* normals; int n, cap; } Soup;

static void soup_add(Soup* s, const double* p, const double* normal) {
    if (s->n == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 4096;
        s->v = realloc(s->v, s->cap * 3 * sizeof(double));
        s->normals = realloc(s->normals, s->cap * 3 * sizeof(double));
    }
    memcpy(s->v + s->n * 3, p, 3 * sizeof(double));
    memcpy(s->normals + s->n++ * 3, normal, 3 * sizeof(double));
}

// The surface where a volume crosses a value. Each cube is cut into six tetrahedra, which unlike
// whole cubes can only be crossed in simple ways.
static int add_isosurface(Figure* f, Input* in) {
    double* taken;
    int n[3];
    if (!volume_shape(in, "isosurface", n)) return 0;
    if (in->nc != 1) return plot_fail("isosurface: give one value");
    double level = in->c[0];
    const double* v = in->a;
    int sx = 1, sy = n[0], sz = n[0] * n[1];
#define VOXEL(i, j, k) v[(i) * sx + (j) * sy + (k) * sz]
    static const int tets[6][4] = {{0, 5, 1, 6}, {0, 1, 2, 6}, {0, 2, 3, 6}, {0, 3, 7, 6}, {0, 7, 4, 6}, {0, 4, 5, 6}};
    static const int corner[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
    Soup soup = {0};
    for (int k = 0; k + 1 < n[2]; k++) for (int j = 0; j + 1 < n[1]; j++) for (int i = 0; i + 1 < n[0]; i++) {
        double val[8], pos[8][3], grad[8][3];
        int above = 0;
        bool ok = true;
        for (int q = 0; q < 8; q++) {
            val[q] = VOXEL(i + corner[q][0], j + corner[q][1], k + corner[q][2]);
            above += val[q] >= level;
            ok &= isfinite(val[q]) != 0;
        }
        if (!ok || above == 0 || above == 8) continue;
        for (int q = 0; q < 8; q++) {
            int at[3] = {i + corner[q][0], j + corner[q][1], k + corner[q][2]};
            const int stride[3] = {sx, sy, sz};
            const double* here = &VOXEL(at[0], at[1], at[2]);
            for (int d = 0; d < 3; d++) {
                pos[q][d] = at[d] + 1;
                double hi = at[d] + 1 < n[d] ? here[stride[d]] : *here, lo = at[d] > 0 ? here[-stride[d]] : *here;
                grad[q][d] = (hi - lo) / ((at[d] + 1 < n[d]) + (at[d] > 0));
            }
        }
        for (int t = 0; t < 6; t++) {
            int in_side[4], out_side[4], ni = 0, no = 0;
            for (int q = 0; q < 4; q++) { int c = tets[t][q]; if (val[c] >= level) in_side[ni++] = c; else out_side[no++] = c; }
            if (ni == 0 || no == 0) continue;
            double p[4][3], g[4][3];
            int pairs[4][2], m = 0;
            if (ni == 2) {
                int order[4][2] = {{0, 0}, {0, 1}, {1, 1}, {1, 0}};
                for (; m < 4; m++) { pairs[m][0] = in_side[order[m][0]]; pairs[m][1] = out_side[order[m][1]]; }
            } else {
                for (; m < 3; m++) { pairs[m][0] = ni == 1 ? in_side[0] : in_side[m]; pairs[m][1] = ni == 1 ? out_side[m] : out_side[0]; }
            }
            for (int q = 0; q < m; q++) {
                int a = pairs[q][0], b = pairs[q][1];
                double s = (level - val[a]) / (val[b] - val[a]);
                for (int d = 0; d < 3; d++) { p[q][d] = pos[a][d] + (pos[b][d] - pos[a][d]) * s; g[q][d] = grad[a][d] + (grad[b][d] - grad[a][d]) * s; }
            }
            for (int q = 0; q < 3; q++) soup_add(&soup, p[q], g[q]);
            if (m == 4) { soup_add(&soup, p[0], g[0]); soup_add(&soup, p[2], g[2]); soup_add(&soup, p[3], g[3]); }
        }
    }
#undef VOXEL
    if (soup.n == 0) return plot_fail("isosurface: nothing in the volume crosses %g", level);
    Artist* a = new_artist(ART_TRIANGLES);
    if (!parse_format(in->format, a)) { free_artist(a); free(soup.v); free(soup.normals); return plot_fail("isosurface: '%s' isn't a colour", in->format); }
    a->lit = true;
    a->nx = soup.n;       // x holds positions and y normals, three numbers for each corner.
    a->x = soup.v;
    a->y = soup.normals;
    for (int i = 0; i < 3; i++) a->param[i] = n[i];
    (void)taken;
    return attach_volume(f, a);
}

// ---------------------------------------------------------------------------

int add_artist(Figure* f, const char* kind, const void* a, const void* b, const void* c, const void* d, const char* format) {
    Input in = {0};
    in.a = read_array(a, &in.na);
    in.b = read_array(b, &in.nb);
    in.c = read_array(c, &in.nc);
    in.d = read_array(d, &in.nd);
    in.format = format ? format : "";
    f->last_count = 0;

    static const struct { const char* name; int id; } kinds[] = {
        {"plot", 0}, {"scatter", 1}, {"bar", 2}, {"barh", 3}, {"stacked", 4}, {"stackedh", 5}, {"hist", 6}, {"boxplot", 7},
        {"stem", 8}, {"stairs", 9}, {"area", 10}, {"fill", 11}, {"errorbar", 12}, {"pie", 13}, {"imshow", 14}, {"imagesc", 15},
        {"contour", 16}, {"contourf", 17}, {"quiver", 18}, {"text", 19}, {"hline", 20}, {"vline", 21}, {"plot3", 22},
        {"scatter3", 23}, {"surf", 24}, {"mesh", 25}, {"surface", 26}, {"contour3", 27}, {"bar3", 28}, {"volshow", 29},
        {"isosurface", 30}, {"slicex", 31}, {"slicey", 32}, {"slicez", 33}, {"text3", 34},
    };
    int id = -1, ok = 0;
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) if (strcmp(kinds[i].name, kind) == 0) id = kinds[i].id;
    Axes* ax = current_axes(f);
    bool has_2d = false;
    for (int i = 0; i < ax->count; i++) has_2d |= ax->artists[i]->kind < ART_LINE3;
    if (id >= 22 && has_2d) ok = plot_fail("%s: these axes already hold a 2D plot; use subplot() or another figure", kind);
    else if (id >= 0 && id < 22 && ax->is3d) ok = plot_fail("%s: these axes are 3D; use subplot() or another figure", kind);
    else switch (id) {
        case 0: ok = add_line(f, &in, kind, ART_LINE); break;
        case 1: ok = add_scatter(f, &in, false); break;
        case 2: ok = add_bars(f, &in, false, false); break;
        case 3: ok = add_bars(f, &in, true, false); break;
        case 4: ok = add_bars(f, &in, false, true); break;
        case 5: ok = add_bars(f, &in, true, true); break;
        case 6: ok = add_hist(f, &in); break;
        case 7: ok = add_boxes(f, &in); break;
        case 8: ok = add_line(f, &in, kind, ART_STEM); break;
        case 9: ok = add_stairs(f, &in); break;
        case 10: ok = add_line(f, &in, kind, ART_AREA); break;
        case 11: ok = add_polygon(f, &in); break;
        case 12: ok = add_line(f, &in, kind, ART_ERROR); break;
        case 13: ok = add_pie(f, &in); break;
        case 14: ok = add_image(f, &in, true); break;
        case 15: ok = add_image(f, &in, false); break;
        case 16: ok = add_contour(f, &in, kind, false); break;
        case 17: ok = add_contour(f, &in, kind, true); break;
        case 18: ok = add_quiver(f, &in); break;
        case 19: ok = add_text(f, &in, false); break;
        case 20: ok = add_rule(f, &in, ART_HLINE); break;
        case 21: ok = add_rule(f, &in, ART_VLINE); break;
        case 22: ok = add_line3(f, &in); break;
        case 23: ok = add_scatter(f, &in, true); break;
        case 24: case 25: case 26: ok = add_surface(f, &in, kind); break;
        case 27: ok = add_contour3(f, &in); break;
        case 28: ok = add_bar3(f, &in); break;
        case 29: ok = add_volume(f, &in); break;
        case 30: ok = add_isosurface(f, &in); break;
        case 31: case 32: case 33: ok = add_slices(f, &in, id - 31); break;
        case 34: ok = add_text(f, &in, true); break;
        default: ok = plot_fail("'%s' isn't a kind of plot", kind);
    }
    free(in.a);
    free(in.b);
    free(in.c);
    free(in.d);
    return ok;
}
