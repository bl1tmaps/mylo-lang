// Lays figures out and draws them. 3D axes are drawn by plot_3d.c.

#include "plot_figure.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Theme theme_of(const Figure* f) {
    if (f->dark) return (Theme){{30, 30, 32}, {22, 22, 24}, {220, 220, 222}, {40, 40, 43}};
    return (Theme){{255, 255, 255}, {255, 255, 255}, {38, 38, 38}, {246, 246, 248}};
}

Rgb artist_color(const Artist* a) { return a->has_color ? a->color : series_color(0); }

// ---------------------------------------------------------------------------
// What the data covers
// ---------------------------------------------------------------------------

static void include(Axis* a, double v) {
    if (!(fabs(v) <= MAX_VALUE) || (a->log && v <= 0)) return;
    a->data_lo = fmin(a->data_lo, v);
    a->data_hi = fmax(a->data_hi, v);
}

static void include_all(Axis* a, const double* v, int n) { for (int i = 0; i < n; i++) include(a, v[i]); }

// Half a cell beyond the centre of the first and last, for images and volumes.
static void include_cells(Axis* a, double first, double last, int n) {
    double half = n > 1 ? (last - first) / (n - 1) / 2 : 0.5;
    include(a, first - half);
    include(a, last + half);
}

void data_range(Axes* ax) {
    Axis *x = &ax->axis[0], *y = &ax->axis[1], *z = &ax->axis[2];
    for (int i = 0; i < 3; i++) {
        ax->axis[i].data_lo = INFINITY;
        ax->axis[i].data_hi = -INFINITY;
        ax->axis[i].sticky_lo = ax->axis[i].sticky_hi = false;
    }
    for (int k = 0; k < ax->count; k++) {
        const Artist* a = ax->artists[k];
        switch (a->kind) {
            case ART_LINE: case ART_SCATTER: case ART_POLYGON:
                include_all(x, a->x, a->nx);
                include_all(y, a->y, a->ny);
                break;
            case ART_AREA:
                include_all(x, a->x, a->nx);
                include_all(y, a->y, a->ny);
                include_all(y, a->z, a->nz);
                x->sticky_lo = x->sticky_hi = true;
                break;
            case ART_STEM:
                include_all(x, a->x, a->nx);
                include_all(y, a->y, a->ny);
                include(y, 0);
                break;
            case ART_ERROR:
                include_all(x, a->x, a->nx);
                for (int i = 0; i < a->nx; i++) { include(y, a->y[i] - a->z[i]); include(y, a->y[i] + a->c[i]); }
                break;
            case ART_BAR: {
                Axis *along = a->horizontal ? y : x, *up = a->horizontal ? x : y;
                for (int i = 0; i < a->nx; i++) {
                    include(along, a->x[i] - a->c[i] / 2);
                    include(along, a->x[i] + a->c[i] / 2);
                    include(up, a->y[i]);
                    include(up, a->z[i]);
                }
                if (a->param[0] > 0 && along->categories_n > 0) {
                    include(along, along->categories[0] - 0.6 * a->param[0]);
                    include(along, along->categories[along->categories_n - 1] + 0.6 * a->param[0]);
                }
                if (up->data_lo >= 0) up->sticky_lo = true;
                if (up->data_hi <= 0) up->sticky_hi = true;
                break;
            }
            case ART_BOX:
                include(x, a->param[0] - 0.6);
                include(x, a->param[0] + 0.6);
                include_all(y, a->y, a->ny);
                break;
            case ART_PIE:
                include(x, -1.3); include(x, 1.3);
                include(y, -1.15); include(y, 1.15);
                break;
            case ART_IMAGE: case ART_HEAT:
                include_cells(x, a->param[0], a->param[1], a->cols);
                include_cells(y, a->param[2], a->param[3], a->rows);
                break;
            case ART_CONTOUR: case ART_CONTOURF:
                include_all(x, a->x, a->nx);
                include_all(y, a->y, a->ny);
                break;
            case ART_QUIVER:
                for (int i = 0; i < a->nx; i++) {
                    include(x, a->x[i]); include(x, a->x[i] + a->z[i] * a->param[0]);
                    include(y, a->y[i]); include(y, a->y[i] + a->c[i] * a->param[0]);
                }
                break;
            case ART_HLINE: include_all(y, a->x, a->nx); break;
            case ART_VLINE: include_all(x, a->x, a->nx); break;
            case ART_TEXT: include(x, a->x[0]); include(y, a->x[1]); break;
            case ART_LINE3: case ART_SCATTER3: case ART_SURFACE: case ART_SEGMENTS3:
                include_all(x, a->x, a->nx);
                include_all(y, a->y, a->ny);
                include_all(z, a->z, a->nz);
                if (a->kind != ART_SURFACE || a->param[0] == 0) break;
                // A slice of a volume.
                // Fall through
            case ART_TRIANGLES:
                // The whole volume, so surfaces at different values share the same axes.
                for (int i = 0; i < 3; i++) { include(&ax->axis[i], 1); include(&ax->axis[i], a->param[i]); }
                break;
            case ART_BAR3:
                include(x, 0.4); include(x, a->cols + 0.6);
                include(y, 0.4); include(y, a->rows + 0.6);
                include_all(z, a->z, a->nz);
                include(z, 0);
                break;
            case ART_VOLUME:
                include(x, 1); include(x, a->cols);
                include(y, 1); include(y, a->rows);
                include(z, 1); include(z, a->layers);
                break;
            case ART_TEXT3: for (int i = 0; i < 3; i++) include(&ax->axis[i], a->x[i]); break;
        }
    }
}

// The values an artist shows through the colormap, or NULL if it has its own colour.
static const double* mapped_values(const Artist* a, int* n) {
    *n = 0;
    switch (a->kind) {
        case ART_HEAT: case ART_CONTOURF: *n = a->nz; return a->z;
        case ART_CONTOUR: case ART_SEGMENTS3: if (a->has_color) return NULL; *n = a->nz; return a->z;
        case ART_SCATTER: case ART_SCATTER3: case ART_BAR3: *n = a->nc; return a->nc ? a->c : NULL;
        case ART_SURFACE: if (a->has_color) return NULL; *n = a->nc; return a->c;
        case ART_VOLUME: *n = a->nc; return a->c;
        default: return NULL;
    }
}

void color_range(const Axes* ax, double* lo, double* hi) {
    if (ax->fixed_clim) { *lo = ax->clim_lo; *hi = ax->clim_hi; return; }
    *lo = INFINITY;
    *hi = -INFINITY;
    for (int k = 0; k < ax->count; k++) {
        int n;
        const double* v = mapped_values(ax->artists[k], &n);
        for (int i = 0; v && i < n; i++) if (isfinite(v[i])) { *lo = fmin(*lo, v[i]); *hi = fmax(*hi, v[i]); }
    }
    if (!(*lo <= *hi)) { *lo = 0; *hi = 1; }
    if (*lo == *hi) { *lo -= 0.5; *hi += 0.5; }
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

typedef struct { double tick, label, title; } Fonts;
static Fonts fonts_of(const Figure* f, double scale) {
    return (Fonts){f->font * scale, f->font * 1.1 * scale, f->font * 1.25 * scale};
}

static double widest(const Ticks* t, double font) {
    double w = 0;
    for (int i = 0; i < t->n; i++) w = fmax(w, text_width(t->label[i], font));
    return w;
}

typedef struct { double l, t, r, b; } Margins;

#define TICK_PAD 6
#define BAR_GAP 16
#define BAR_WIDTH 16

// Space under the axes for the x tick labels.
static double x_label_height(const Axis* x, double font, double scale) {
    if (x->hidden) return 4 * scale;
    double h = x->ticks.slanted ? widest(&x->ticks, font) * 0.707 + font * 0.6 : font * 0.75;
    return h + TICK_PAD * scale;
}

static double legend_width(const Axes* ax, double font, double scale) {
    double w = 0;
    for (int i = 0; i < ax->count; i++) if (ax->artists[i]->label && ax->artists[i]->label[0]) w = fmax(w, text_width(ax->artists[i]->label, font));
    return w > 0 ? w + 48 * scale : 0;
}

static bool legend_outside(const Axes* ax) { return ax->legend && strcmp(ax->legend_at, "outside") == 0; }

static Margins margins_of(const Figure* f, const Axes* ax, double s) {
    Fonts font = fonts_of(f, s);
    Margins m = {8 * s, 8 * s, 10 * s, 8 * s};
    if (ax->title) m.t += font.title * 1.15;
    if (!ax->is3d && !ax->off) {
        const Axis *x = &ax->axis[0], *y = &ax->axis[1];
        if (!y->hidden) m.l = widest(&y->ticks, font.tick) + (TICK_PAD + 2) * s;
        if (ax->axis_label[1]) m.l += font.label + 8 * s;
        if (y->ticks.note[0] && !y->hidden) m.t += font.tick * 1.2;
        m.b = x_label_height(x, font.tick, s) + 4 * s;
        if (ax->axis_label[0] || (x->ticks.note[0] && !x->hidden)) m.b += font.label + 8 * s;
        if (!x->hidden && x->ticks.n > 0 && !x->ticks.slanted) m.r = fmax(m.r, text_width(x->ticks.label[x->ticks.n - 1], font.tick) / 2 + 4 * s);
        if (x->ticks.slanted && x->ticks.n > 0) m.l = fmax(m.l, text_width(x->ticks.label[0], font.tick) * 0.707 - 10 * s);
    }
    if (ax->is3d && !ax->off && !ax->axis[2].hidden) {
        m.l = widest(&ax->axis[2].ticks, font.tick) + 10 * s + (ax->axis_label[2] || ax->axis[2].ticks.note[0] ? font.label + 12 * s : 0);
    }
    if (ax->colorbar) {
        m.r += (BAR_GAP + BAR_WIDTH + TICK_PAD) * s + widest(&ax->bar.ticks, font.tick);
        if (ax->colorbar_label) m.r += font.label + 8 * s;
        if (ax->bar.ticks.note[0] && !(ax->axis[1].ticks.note[0] && !ax->is3d)) m.t += font.tick * 1.2;
    }
    if (legend_outside(ax)) m.r += legend_width(ax, font.tick, s) + 8 * s;
    return m;
}

static void layout(Figure* f, double w, double h, double s) {
    Fonts font = fonts_of(f, s);
    double top = f->title ? font.title * 1.15 + 14 * s : 0;
    Margins* m = malloc(f->count * sizeof(Margins));
    if (!m) return;
    for (int i = 0; i < f->count; i++) {
        Axes* ax = f->axes[i];
        data_range(ax);
        ax->bar.mode = LIMITS_TIGHT;
        color_range(ax, &ax->bar.data_lo, &ax->bar.data_hi);
        ax->bar.set_minor = 0;
        // A first guess, to measure labels with.
        double cw = w / ax->cols * 0.8, ch = (h - top) / ax->rows * 0.8;
        for (int d = 0; d < 3; d++) axis_layout(&ax->axis[d], d == 0 ? cw : ch, font.tick, d == 0);
        axis_layout(&ax->bar, ch, font.tick, false);
    }
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < f->count; i++) m[i] = margins_of(f, f->axes[i], s);
        // Axes in the same row or column of the grid line up.
        for (int i = 0; i < f->count; i++) {
            const Axes* a = f->axes[i];
            for (int j = 0; j < f->count; j++) {
                const Axes* b = f->axes[j];
                if (a->rows != b->rows || a->cols != b->cols || a->off != b->off || a->is3d != b->is3d) continue;
                if (a->first % a->cols == b->first % b->cols) m[i].l = m[j].l = fmax(m[i].l, m[j].l);
                if (a->last % a->cols == b->last % b->cols) m[i].r = m[j].r = fmax(m[i].r, m[j].r);
                if (a->first / a->cols == b->first / b->cols) m[i].t = m[j].t = fmax(m[i].t, m[j].t);
                if (a->last / a->cols == b->last / b->cols) m[i].b = m[j].b = fmax(m[i].b, m[j].b);
            }
        }
        for (int i = 0; i < f->count; i++) {
            Axes* ax = f->axes[i];
            double pad = 8 * s, gap = 10 * s;
            double cw = (w - 2 * pad - gap * (ax->cols - 1)) / ax->cols, ch = (h - top - 2 * pad - gap * (ax->rows - 1)) / ax->rows;
            int c0 = ax->first % ax->cols, r0 = ax->first / ax->cols, c1 = ax->last % ax->cols, r1 = ax->last / ax->cols;
            ax->x0 = pad + c0 * (cw + gap) + m[i].l;
            ax->x1 = pad + c1 * (cw + gap) + cw - m[i].r;
            ax->y0 = top + pad + r0 * (ch + gap) + m[i].t;
            ax->y1 = top + pad + r1 * (ch + gap) + ch - m[i].b;
            if (ax->x1 < ax->x0 + 10) ax->x1 = ax->x0 + 10;
            if (ax->y1 < ax->y0 + 10) ax->y1 = ax->y0 + 10;
            if (ax->equal && !ax->is3d && !ax->axis[0].log && !ax->axis[1].log) {
                double rx = ax->axis[0].hi - ax->axis[0].lo, ry = ax->axis[1].hi - ax->axis[1].lo;
                double unit = fmin((ax->x1 - ax->x0) / rx, (ax->y1 - ax->y0) / ry);
                double cx = (ax->x0 + ax->x1) / 2, cy = (ax->y0 + ax->y1) / 2;
                ax->x0 = cx - rx * unit / 2; ax->x1 = cx + rx * unit / 2;
                ax->y0 = cy - ry * unit / 2; ax->y1 = cy + ry * unit / 2;
            }
            ax->x0 = floor(ax->x0) + 0.5; ax->x1 = floor(ax->x1) + 0.5;
            ax->y0 = floor(ax->y0) + 0.5; ax->y1 = floor(ax->y1) + 0.5;
            ax->bar_x = ax->x1 + BAR_GAP * s;
            if (ax->is3d) {
                for (int d = 0; d < 3; d++) axis_layout(&ax->axis[d], axis3d_length(ax, d, s), font.tick, d < 2);
            } else {
                axis_layout(&ax->axis[0], ax->x1 - ax->x0, font.tick, true);
                axis_layout(&ax->axis[1], ax->y1 - ax->y0, font.tick, false);
            }
            axis_layout(&ax->bar, ax->y1 - ax->y0, font.tick, false);
        }
    }
    free(m);
}

void relayout(Figure* f, int w, int h) { layout(f, w, h, fmin((double)w / f->width, (double)h / f->height)); }
void layout_figure(Figure* f) { layout(f, f->width, f->height, 1); }

// ---------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------

static double px(const Axes* ax, double v) { return ax->x0 + axis_place(&ax->axis[0], v) * (ax->x1 - ax->x0); }
static double py(const Axes* ax, double v) { return ax->y1 - axis_place(&ax->axis[1], v) * (ax->y1 - ax->y0); }

// Where a bar or area starts. Zero has no place on a log axis, so it's the end of the axis.
static double base_place(const Axis* a, double v, double at) {
    if (isfinite(at)) return at;
    return a->log && v <= 0 ? (a->reversed ? 1e5 : -1e5) : at;
}

static Pt* to_pixels(const Axes* ax, const double* x, const double* y, int n) {
    Pt* p = malloc((n ? n : 1) * sizeof(Pt));
    for (int i = 0; p && i < n; i++) p[i] = (Pt){px(ax, x[i]), py(ax, y[i])};
    return p;
}

void draw_marker(Canvas* c, char m, double x, double y, double size, Rgb fill, Rgb edge, bool hollow, double alpha, double scale) {
    if (!isfinite(x) || !isfinite(y) || !m) return;
    double r = size / 2, w = fmax(1.0, scale * 1.1);
    if (x < c->clip.x0 - r || x > c->clip.x1 + r || y < c->clip.y0 - r || y > c->clip.y1 + r) return;
    Pt p[12];
    int n = 0;
    switch (m) {
        case '.': fill_circle(c, x, y, r * 0.5, fill, alpha); return;
        case 'o':
            if (!hollow) fill_circle(c, x, y, r, fill, alpha);
            if (hollow || memcmp(&fill, &edge, sizeof(Rgb)) != 0) stroke_circle(c, x, y, r - w / 2, w, edge, alpha);
            return;
        case '+': case 'x': case '*': {
            int lines = m == '*' ? 3 : 2;
            double start = m == 'x' ? PI / 4 : m == '*' ? PI / 2 : 0;
            for (int i = 0; i < lines; i++) {
                double a = start + i * PI / lines;
                p[n++] = (Pt){x - r * cos(a), y - r * sin(a)};
                p[n++] = (Pt){x + r * cos(a), y + r * sin(a)};
            }
            stroke_segments(c, p, lines, w, hollow ? edge : fill, alpha);
            return;
        }
        case 's': for (int i = 0; i < 4; i++) p[n++] = (Pt){x + (i == 1 || i == 2 ? r : -r) * 0.9, y + (i >= 2 ? r : -r) * 0.9}; break;
        case 'd': for (int i = 0; i < 4; i++) p[n++] = (Pt){x + cos(i * PI / 2) * r * 1.1, y + sin(i * PI / 2) * r * 1.1}; break;
        case 'p': case 'h': {
            int points = m == 'p' ? 5 : 6;
            for (int i = 0; i < points * 2; i++) {
                double a = -PI / 2 + i * PI / points, q = i % 2 ? r * (m == 'p' ? 0.45 : 0.6) : r * 1.15;
                p[n++] = (Pt){x + cos(a) * q, y + sin(a) * q};
            }
            break;
        }
        default: {
            double turn = m == '^' ? -PI / 2 : m == 'v' ? PI / 2 : m == '<' ? PI : 0;
            for (int i = 0; i < 3; i++) p[n++] = (Pt){x + cos(turn + i * 2 * PI / 3) * r * 1.15, y + sin(turn + i * 2 * PI / 3) * r * 1.15};
        }
    }
    if (!hollow) fill_polygon(c, p, n, fill, alpha);
    if (hollow || memcmp(&fill, &edge, sizeof(Rgb)) != 0) { p[n] = p[0]; stroke_line(c, p, n + 1, w, LINE_SOLID, scale, edge, alpha); }
}

// Markers inside the axes are drawn whole, even when they hang over the edge.
static void place_marker(Canvas* c, const Axes* ax, const Artist* a, double x, double y, double size, Rgb fill, Rgb edge, double s) {
    if (x < ax->x0 - 0.5 || x > ax->x1 + 0.5 || y < ax->y0 - 0.5 || y > ax->y1 + 0.5) return;
    Clip kept = c->clip;
    canvas_unclip(c);
    draw_marker(c, a->marker, x, y, size * s, fill, edge, a->hollow, a->alpha, s);
    c->clip = kept;
}

int lower_bound(const double* v, int n, double at) {
    int l = 0, r = n - 2;
    while (l < r) { int m = (l + r + 1) / 2; if (v[m] <= at) l = m; else r = m - 1; }
    return l;
}

void contour_segments(const double* x, int cols, const double* y, int rows, const double* z, double level, SegmentFn fn, void* to) {
    static const int di[] = {0, 1, 1, 0, 0}, dj[] = {0, 0, 1, 1, 0};
    for (int j = 0; j + 1 < rows; j++) for (int i = 0; i + 1 < cols; i++) {
        Pt p[4];
        int n = 0;
        for (int e = 0; e < 4; e++) {
            int i0 = i + di[e], j0 = j + dj[e], i1 = i + di[e + 1], j1 = j + dj[e + 1];
            double z0 = z[j0 * cols + i0], z1 = z[j1 * cols + i1];
            if (!isfinite(z0) || !isfinite(z1) || (z0 < level) == (z1 < level)) continue;
            double t = (level - z0) / (z1 - z0);
            p[n++] = (Pt){x[i0] + (x[i1] - x[i0]) * t, y[j0] + (y[j1] - y[j0]) * t};
        }
        for (int s = 0; s + 1 < n; s += 2) fn(to, p[s], p[s + 1]);
    }
}

typedef struct { const Axes* ax; Pt* p; int n, cap; } Segments;

static void keep_segment(void* to, Pt a, Pt b) {
    Segments* s = to;
    if (s->n + 2 > s->cap) {
        int cap = s->cap ? s->cap * 2 : 1024;
        Pt* grown = realloc(s->p, cap * sizeof(Pt));
        if (!grown) return;
        s->p = grown;
        s->cap = cap;
    }
    s->p[s->n++] = (Pt){px(s->ax, a.x), py(s->ax, a.y)};
    s->p[s->n++] = (Pt){px(s->ax, b.x), py(s->ax, b.y)};
}

static double unmix(double v, double lo, double hi) { return clamp((v - lo) / (hi - lo), 0, 1); }

static void draw_contour(Canvas* c, const Axes* ax, const Artist* a, double s, Rgb ink) {
    double lo, hi;
    color_range(ax, &lo, &hi);
    if (a->kind == ART_CONTOURF) {
        // Each band takes the colour of its lower level, and four samples a pixel smooth the edges.
        int w = c->clip.x1 - c->clip.x0;
        double* at = malloc((w > 0 ? w : 1) * 2 * sizeof(double));
        int* col = malloc((w > 0 ? w : 1) * 2 * sizeof(int));
        Rgb* bands = malloc((a->nc + 1) * sizeof(Rgb));
        if (!at || !col || !bands) { free(at); free(col); free(bands); return; }
        for (int b = 0; b <= a->nc; b++) bands[b] = colormap_at(ax->colormap, unmix(b ? a->c[b - 1] : lo, lo, hi));
        for (int i = 0; i < 2 * w; i++) {
            double x = axis_value(&ax->axis[0], (c->clip.x0 + (i + 0.5) / 2 - ax->x0) / (ax->x1 - ax->x0));
            col[i] = x < a->x[0] || x > a->x[a->cols - 1] ? -1 : lower_bound(a->x, a->cols, x);
            at[i] = col[i] < 0 ? 0 : (x - a->x[col[i]]) / (a->x[col[i] + 1] - a->x[col[i]]);
        }
        for (int row = c->clip.y0; row < c->clip.y1; row++) {
            for (int i = 0; i < w; i++) {
                int sum[3] = {0}, hits = 0;
                for (int q = 0; q < 4; q++) {
                    int k = 2 * i + (q & 1);
                    double y = axis_value(&ax->axis[1], (ax->y1 - (row + ((q >> 1) + 0.5) / 2)) / (ax->y1 - ax->y0));
                    if (col[k] < 0 || y < a->y[0] || y > a->y[a->rows - 1]) continue;
                    int j = lower_bound(a->y, a->rows, y);
                    double v = (y - a->y[j]) / (a->y[j + 1] - a->y[j]), u = at[k];
                    const double* z = a->z + j * a->cols + col[k];
                    double value = (z[0] * (1 - u) + z[1] * u) * (1 - v) + (z[a->cols] * (1 - u) + z[a->cols + 1] * u) * v;
                    if (!isfinite(value)) continue;
                    int band = 0;
                    while (band < a->nc && value >= a->c[band]) band++;
                    sum[0] += bands[band].r; sum[1] += bands[band].g; sum[2] += bands[band].b;
                    hits++;
                }
                if (hits) fill_rect(c, c->clip.x0 + i, row, c->clip.x0 + i + 1, row + 1,
                                    (Rgb){(unsigned char)(sum[0] / hits), (unsigned char)(sum[1] / hits), (unsigned char)(sum[2] / hits)}, a->alpha * hits / 4.0);
            }
        }
        free(at);
        free(col);
        free(bands);
    }
    for (int k = 0; k < a->nc; k++) {
        Segments seg = {ax, NULL, 0, 0};
        contour_segments(a->x, a->cols, a->y, a->rows, a->z, a->c[k], keep_segment, &seg);
        Rgb color = a->kind == ART_CONTOURF ? (a->has_color ? a->color : ink) : a->has_color ? a->color : colormap_at(ax->colormap, unmix(a->c[k], lo, hi));
        stroke_segments(c, seg.p, seg.n / 2, a->width * s, color, a->kind == ART_CONTOURF && !a->has_color ? 0.35 : a->alpha);
        free(seg.p);
    }
}

// Goes through the pixels and finds the cells under each, averaging when there are several.
static void draw_image(Canvas* c, const Axes* ax, const Artist* a) {
    double lo, hi;
    color_range(ax, &lo, &hi);
    int channels = a->kind == ART_IMAGE ? 3 : 1;
    double stepx = a->cols > 1 ? (a->param[1] - a->param[0]) / (a->cols - 1) : 1, stepy = a->rows > 1 ? (a->param[3] - a->param[2]) / (a->rows - 1) : 1;
    int w = c->clip.x1 - c->clip.x0;
    int* from = malloc((w > 0 ? w : 1) * 2 * sizeof(int));
    if (!from) return;
    for (int i = 0; i < w; i++) {
        // The cells from the left to the right edge of the pixel.
        int cell[2];
        for (int e = 0; e < 2; e++) {
            double x = axis_value(&ax->axis[0], (c->clip.x0 + i + (e ? 0.999 : 0.001) - ax->x0) / (ax->x1 - ax->x0));
            cell[e] = (int)clamp(floor((x - a->param[0]) / stepx + 0.5), -1, a->cols);
        }
        int big = abs(cell[1] - cell[0]) > 1;
        double x = axis_value(&ax->axis[0], (c->clip.x0 + i + 0.5 - ax->x0) / (ax->x1 - ax->x0));
        int mid = (int)clamp(floor((x - a->param[0]) / stepx + 0.5), -1, a->cols);
        from[2 * i] = big ? (cell[0] < cell[1] ? cell[0] : cell[1]) : mid;
        from[2 * i + 1] = big ? (cell[0] > cell[1] ? cell[0] : cell[1]) - 1 : mid;
    }
    for (int row = c->clip.y0; row < c->clip.y1; row++) {
        int cell[2];
        for (int e = 0; e < 2; e++) {
            double y = axis_value(&ax->axis[1], (ax->y1 - row - (e ? 0.999 : 0.001)) / (ax->y1 - ax->y0));
            cell[e] = (int)clamp(floor((y - a->param[2]) / stepy + 0.5), -1, a->rows);
        }
        double y = axis_value(&ax->axis[1], (ax->y1 - row - 0.5) / (ax->y1 - ax->y0));
        int mid = (int)clamp(floor((y - a->param[2]) / stepy + 0.5), -1, a->rows), r0 = mid, r1 = mid;
        if (abs(cell[1] - cell[0]) > 1) { r0 = cell[0] < cell[1] ? cell[0] : cell[1]; r1 = (cell[0] > cell[1] ? cell[0] : cell[1]) - 1; }
        for (int i = 0; i < w; i++) {
            double sum[3] = {0};
            int n = 0;
            for (int j = r0 < 0 ? 0 : r0; j <= r1 && j < a->rows; j++) {
                for (int k = from[2 * i] < 0 ? 0 : from[2 * i]; k <= from[2 * i + 1] && k < a->cols; k++) {
                    const double* v = a->z + ((size_t)j * a->cols + k) * channels;
                    if (!isfinite(v[0])) continue;   // Missing cells show the background.
                    for (int q = 0; q < channels; q++) sum[q] += v[q];
                    n++;
                }
            }
            if (!n) continue;
            Rgb color = channels == 1 ? colormap_at(ax->colormap, unmix(sum[0] / n, lo, hi))
                                      : (Rgb){(unsigned char)clamp(sum[0] / n + 0.5, 0, 255), (unsigned char)clamp(sum[1] / n + 0.5, 0, 255), (unsigned char)clamp(sum[2] / n + 0.5, 0, 255)};
            fill_rect(c, c->clip.x0 + i, row, c->clip.x0 + i + 1, row + 1, color, a->alpha);
        }
    }
    free(from);
}

static void draw_bars(Canvas* c, const Axes* ax, const Artist* a, double s, Rgb ink) {
    const Axis *along = &ax->axis[a->horizontal ? 1 : 0], *up = &ax->axis[a->horizontal ? 0 : 1];
    double la = a->horizontal ? ax->y1 - ax->y0 : ax->x1 - ax->x0, lu = a->horizontal ? ax->x1 - ax->x0 : ax->y1 - ax->y0;
    bool touching = a->param[1] != 0;
    for (int i = 0; i < a->nx; i++) {
        if (!isfinite(a->y[i])) continue;
        double p0 = axis_place(along, a->x[i] - a->c[i] / 2) * la, p1 = axis_place(along, a->x[i] + a->c[i] / 2) * la;
        double v0 = base_place(up, a->z[i], axis_place(up, a->z[i])) * lu, v1 = base_place(up, a->y[i], axis_place(up, a->y[i])) * lu;
        if (!isfinite(p0) || !isfinite(p1) || a->y[i] == a->z[i]) continue;
        double x0 = a->horizontal ? ax->x0 + v0 : ax->x0 + p0, x1 = a->horizontal ? ax->x0 + v1 : ax->x0 + p1;
        double y0 = a->horizontal ? ax->y1 - p0 : ax->y1 - v0, y1 = a->horizontal ? ax->y1 - p1 : ax->y1 - v1;
        // Whole pixels keep the edges crisp.
        x0 = floor(x0 + 0.5); x1 = floor(x1 + 0.5); y0 = floor(y0 + 0.5); y1 = floor(y1 + 0.5);
        fill_rect(c, x0, y0, x1, y1, a->color, a->alpha);
        if (a->has_edge || (touching && fabs(x1 - x0) > 3)) {
            Rgb edge = a->has_edge ? a->edge : ink;
            double w = a->width * s;
            fill_hline(c, x0, x1, y0, w, edge, 1);
            fill_hline(c, x0, x1, y1, w, edge, 1);
            fill_vline(c, x0, fmin(y0, y1), fmax(y0, y1), w, edge, 1);
            fill_vline(c, x1, fmin(y0, y1), fmax(y0, y1), w, edge, 1);
        }
    }
    // The line the bars stand on.
    if (!touching && a->nx && a->z[0] == 0 && !up->log) {
        double at = axis_place(up, 0) * lu;
        if (a->horizontal) fill_vline(c, ax->x0 + at, ax->y0, ax->y1, s, ink, 1);
        else fill_hline(c, ax->x0, ax->x1, ax->y1 - at, s, ink, 1);
    }
}

static void draw_box(Canvas* c, const Axes* ax, const Artist* a, double s, Theme th) {
    BoxStats b = box_stats(a->y, a->ny);
    Rgb color = a->has_color ? a->color : series_color(0), median = a->has_edge ? a->edge : series_color(1);
    double mid = px(ax, a->param[0]), half = fabs(px(ax, a->param[0] + 0.25) - mid), cap = half / 2, w = fmax(1, a->width * 1.2 * s);
    double q1 = py(ax, b.q1), q3 = py(ax, b.q3), low = py(ax, b.low), high = py(ax, b.high);
    fill_vline(c, mid, fmin(q3, high), fmax(q3, high), w, th.ink, 0.8);
    fill_vline(c, mid, fmin(q1, low), fmax(q1, low), w, th.ink, 0.8);
    fill_hline(c, mid - cap, mid + cap, high, w, th.ink, 0.8);
    fill_hline(c, mid - cap, mid + cap, low, w, th.ink, 0.8);
    fill_rect(c, mid - half, fmin(q1, q3), mid + half, fmax(q1, q3), mix(th.paper, color, 0.25), 1);
    Pt box[] = {{mid - half, q1}, {mid + half, q1}, {mid + half, q3}, {mid - half, q3}, {mid - half, q1}};
    stroke_line(c, box, 5, w, LINE_SOLID, s, color, 1);
    fill_hline(c, mid - half, mid + half, py(ax, b.median), 2 * s, median, 1);
    for (int i = 0; i < a->ny; i++) {
        if (a->y[i] < b.low || a->y[i] > b.high) draw_marker(c, a->marker ? a->marker : 'o', mid, py(ax, a->y[i]), a->size * 0.9 * s, median, median, true, 1, s);
    }
}

static void draw_pie(Canvas* c, const Figure* f, const Axes* ax, const Artist* a, double s, Theme th) {
    double total = 0, turn = 0, cx = px(ax, 0), cy = py(ax, 0), r = fabs(px(ax, 1) - cx), font = f->font * s;
    for (int i = 0; i < a->nx; i++) total += a->x[i];
    for (int i = 0; i < a->nx; i++) {
        double share = a->x[i] / total, a0 = turn * 2 * PI, a1 = (turn + share) * 2 * PI;
        turn += share;
        if (share <= 0) continue;
        int steps = (int)(share * 180) + 2;
        Pt* p = malloc((steps + 2) * sizeof(Pt));
        if (!p) return;
        p[0] = (Pt){cx, cy};
        for (int k = 0; k <= steps; k++) {
            double t = a0 + (a1 - a0) * k / steps;
            p[k + 1] = (Pt){cx + r * sin(t), cy - r * cos(t)};   // Clockwise from the top.
        }
        fill_polygon(c, p, steps + 2, series_color(i), a->alpha);
        free(p);
        double mid = (a0 + a1) / 2, sx = sin(mid), sy = -cos(mid);
        char percent[16];
        snprintf(percent, sizeof(percent), share < 0.00995 ? "%.1f%%" : "%.0f%%", share * 100);
        const char* name = i < a->names_n ? a->names[i] : percent;
        draw_text(c, cx + sx * (r + 8 * s), cy + sy * (r + 8 * s), name, font, 0, (1 - sx) / 2, (1 - sy) / 2, th.ink);
        if (i < a->names_n && share > 0.04) draw_text(c, cx + sx * r * 0.65, cy + sy * r * 0.65, percent, font, 0, 0.5, 0.5, (Rgb){255, 255, 255});
    }
    // Gaps between the slices.
    turn = 0;
    for (int i = 0; i < a->nx && a->nx > 1; i++) {
        Pt p[2] = {{cx, cy}, {cx + (r + s) * sin(turn * 2 * PI), cy - (r + s) * cos(turn * 2 * PI)}};
        stroke_line(c, p, 2, 1.5 * s, LINE_SOLID, s, th.background, 1);
        turn += a->x[i] / total;
    }
}

static void draw_arrows(Canvas* c, const Axes* ax, const Artist* a, double s) {
    Pt* p = malloc((a->nx ? a->nx : 1) * 6 * sizeof(Pt));
    int n = 0;
    if (!p) return;
    for (int i = 0; i < a->nx; i++) {
        Pt from = {px(ax, a->x[i]), py(ax, a->y[i])};
        Pt to = {px(ax, a->x[i] + a->z[i] * a->param[0]), py(ax, a->y[i] + a->c[i] * a->param[0])};
        double dx = to.x - from.x, dy = to.y - from.y, len = hypot(dx, dy);
        if (!(len > 0.5)) continue;
        double head = fmin(len * 0.33, 9 * s) / len;
        p[n++] = from; p[n++] = to;
        for (int e = -1; e <= 1; e += 2) {
            p[n++] = to;
            p[n++] = (Pt){to.x - (dx + e * dy * 0.45) * head, to.y - (dy - e * dx * 0.45) * head};
        }
    }
    stroke_segments(c, p, n / 2, a->width * s, a->color, a->alpha);
    free(p);
}

static void draw_artist(Canvas* c, const Figure* f, const Axes* ax, const Artist* a, double s, Theme th) {
    Rgb color = artist_color(a), edge = a->has_edge ? a->edge : color;
    Pt* p;
    switch (a->kind) {
        case ART_LINE:
            if (!(p = to_pixels(ax, a->x, a->y, a->nx))) return;
            stroke_line(c, p, a->nx, a->width * s, a->style, s, color, a->alpha);
            for (int i = 0; i < a->nx; i++) place_marker(c, ax, a, p[i].x, p[i].y, a->size, color, edge, s);
            free(p);
            break;
        case ART_SCATTER: {
            double lo, hi;
            color_range(ax, &lo, &hi);
            for (int i = 0; i < a->nx; i++) {
                if (a->nc && !isfinite(a->c[i])) continue;
                Rgb fill = a->nc ? colormap_at(ax->colormap, unmix(a->c[i], lo, hi)) : color;
                place_marker(c, ax, a, px(ax, a->x[i]), py(ax, a->y[i]), a->nz ? a->z[i] : a->size, fill, a->has_edge ? a->edge : fill, s);
            }
            break;
        }
        case ART_BAR: draw_bars(c, ax, a, s, th.ink); break;
        case ART_AREA: {
            // Each run of present values is a shape of its own.
            for (int i = 0; i < a->nx;) {
                int n = 0;
                while (i + n < a->nx && isfinite(a->x[i + n]) && isfinite(a->y[i + n]) && isfinite(a->z[i + n])) n++;
                if (n > 1 && (p = malloc(2 * n * sizeof(Pt)))) {
                    for (int k = 0; k < n; k++) {
                        p[k] = (Pt){px(ax, a->x[i + k]), ax->y1 - base_place(&ax->axis[1], a->y[i + k], axis_place(&ax->axis[1], a->y[i + k])) * (ax->y1 - ax->y0)};
                        p[2 * n - 1 - k] = (Pt){p[k].x, ax->y1 - base_place(&ax->axis[1], a->z[i + k], axis_place(&ax->axis[1], a->z[i + k])) * (ax->y1 - ax->y0)};
                    }
                    fill_polygon(c, p, 2 * n, color, a->alpha);
                    if (a->param[0] == 0) stroke_line(c, p, n, a->width * s, a->style, s, a->has_edge ? a->edge : color, 1);
                    free(p);
                }
                i += n + 1;
            }
            break;
        }
        case ART_POLYGON:
            if (!(p = to_pixels(ax, a->x, a->y, a->nx))) return;
            fill_polygon(c, p, a->nx, color, a->alpha);
            if (a->has_edge) { Pt close[2] = {p[a->nx - 1], p[0]}; stroke_line(c, p, a->nx, a->width * s, LINE_SOLID, s, edge, 1); stroke_line(c, close, 2, a->width * s, LINE_SOLID, s, edge, 1); }
            free(p);
            break;
        case ART_STEM: {
            double zero = ax->y1 - base_place(&ax->axis[1], 0, axis_place(&ax->axis[1], 0)) * (ax->y1 - ax->y0);
            for (int i = 0; i < a->nx; i++) {
                double x = px(ax, a->x[i]), y = py(ax, a->y[i]), r = a->hollow ? a->size * s / 2 : 0;
                if (!isfinite(x) || !isfinite(y)) continue;
                double end = fabs(y - zero) > r ? y + (y < zero ? r : -r) : zero;
                fill_vline(c, x, fmin(end, zero), fmax(end, zero), a->width * s, color, a->alpha);
                place_marker(c, ax, a, x, y, a->size, color, edge, s);
            }
            fill_hline(c, ax->x0, ax->x1, zero, s, th.ink, 1);
            break;
        }
        case ART_ERROR:
            if (!(p = to_pixels(ax, a->x, a->y, a->nx))) return;
            stroke_line(c, p, a->nx, a->width * s, a->style, s, color, a->alpha);
            for (int i = 0; i < a->nx; i++) {
                double lo = py(ax, a->y[i] - a->z[i]), hi = py(ax, a->y[i] + a->c[i]), cap = 4 * s;
                if (!isfinite(p[i].x) || !isfinite(lo) || !isfinite(hi)) continue;
                fill_vline(c, p[i].x, fmin(lo, hi), fmax(lo, hi), s, color, a->alpha);
                fill_hline(c, p[i].x - cap, p[i].x + cap, lo, s, color, a->alpha);
                fill_hline(c, p[i].x - cap, p[i].x + cap, hi, s, color, a->alpha);
                place_marker(c, ax, a, p[i].x, p[i].y, a->size, color, edge, s);
            }
            free(p);
            break;
        case ART_BOX: draw_box(c, ax, a, s, th); break;
        case ART_PIE: draw_pie(c, f, ax, a, s, th); break;
        case ART_IMAGE: case ART_HEAT: draw_image(c, ax, a); break;
        case ART_CONTOUR: case ART_CONTOURF: draw_contour(c, ax, a, s, th.ink); break;
        case ART_QUIVER: draw_arrows(c, ax, a, s); break;
        case ART_TEXT:
            draw_text(c, px(ax, a->x[0]), py(ax, a->x[1]), a->label, a->size * s * f->font / 12, 0, 0, 0.5, a->has_color ? a->color : th.ink);
            break;
        case ART_HLINE: case ART_VLINE:
            for (int i = 0; i < a->nx; i++) {
                bool across = a->kind == ART_HLINE;
                double at = floor(across ? py(ax, a->x[i]) : px(ax, a->x[i])) + 0.5;
                Pt line[2] = {{across ? ax->x0 : at, across ? at : ax->y0}, {across ? ax->x1 : at, across ? at : ax->y1}};
                stroke_line(c, line, 2, fmax(1, a->width * s), a->style, s, a->has_color ? a->color : th.ink, a->alpha);
            }
            break;
        default: break;
    }
}

static void draw_grid(Canvas* c, const Axes* ax, double s, Rgb ink) {
    for (int d = 0; d < 2; d++) {
        const Axis* a = &ax->axis[d];
        for (int pass = 0; pass < 2; pass++) {
            bool minor = pass == 0;
            if (minor ? !ax->minor_grid : !ax->grid) continue;
            for (int i = 0; i < (minor ? a->ticks.minor_n : a->ticks.n); i++) {
                double v = minor ? a->ticks.minor[i] : a->ticks.at[i];
                if (d == 0) fill_vline(c, px(ax, v), ax->y0, ax->y1, s, ink, minor ? 0.07 : 0.15);
                else fill_hline(c, ax->x0, ax->x1, py(ax, v), s, ink, minor ? 0.07 : 0.15);
            }
        }
    }
}

static void draw_frame(Canvas* c, const Figure* f, const Axes* ax, double s, Theme th) {
    Fonts font = fonts_of(f, s);
    const Axis *x = &ax->axis[0], *y = &ax->axis[1];
    double line = s, tick = 5 * s;
    for (int i = 0; !x->hidden && i < x->ticks.n + x->ticks.minor_n; i++) {
        bool minor = i >= x->ticks.n;
        double at = px(ax, minor ? x->ticks.minor[i - x->ticks.n] : x->ticks.at[i]), len = minor ? tick * 0.6 : tick;
        fill_vline(c, at, ax->y1 - len, ax->y1, line, th.ink, 1);
        fill_vline(c, at, ax->y0, ax->y0 + len, line, th.ink, 1);
        if (minor) continue;
        if (x->ticks.slanted) draw_text(c, at + font.tick * 0.3, ax->y1 + TICK_PAD * s, x->ticks.label[i], font.tick, 45, 1, 0, th.ink);
        else draw_text(c, at, ax->y1 + TICK_PAD * s, x->ticks.label[i], font.tick, 0, 0.5, 0, th.ink);
    }
    for (int i = 0; !y->hidden && i < y->ticks.n + y->ticks.minor_n; i++) {
        bool minor = i >= y->ticks.n;
        double at = py(ax, minor ? y->ticks.minor[i - y->ticks.n] : y->ticks.at[i]), len = minor ? tick * 0.6 : tick;
        fill_hline(c, ax->x0, ax->x0 + len, at, line, th.ink, 1);
        fill_hline(c, ax->x1 - len, ax->x1, at, line, th.ink, 1);
        if (!minor) draw_text(c, ax->x0 - TICK_PAD * s, at, y->ticks.label[i], font.tick, 0, 1, 0.5, th.ink);
    }
    double grow = line / 2;   // So the lines meet at the corners.
    fill_hline(c, ax->x0 - grow, ax->x1 + grow, ax->y0, line, th.ink, 1);
    fill_hline(c, ax->x0 - grow, ax->x1 + grow, ax->y1, line, th.ink, 1);
    fill_vline(c, ax->x0, ax->y0, ax->y1, line, th.ink, 1);
    fill_vline(c, ax->x1, ax->y0, ax->y1, line, th.ink, 1);

    double under = ax->y1 + x_label_height(x, font.tick, s) + 7 * s;
    if (!x->hidden && x->ticks.note[0]) draw_text(c, ax->x1, under, x->ticks.note, font.tick, 0, 1, 0, th.ink);
    if (!y->hidden && y->ticks.note[0]) draw_text(c, ax->x0, ax->y0 - 5 * s, y->ticks.note, font.tick, 0, 0, 1, th.ink);
    if (ax->axis_label[0]) draw_text(c, (ax->x0 + ax->x1) / 2, under, ax->axis_label[0], font.label, 0, 0.5, 0, th.ink);
    if (ax->axis_label[1]) {
        double left = y->hidden ? 4 * s : widest(&y->ticks, font.tick) + (TICK_PAD + 8) * s;
        draw_text(c, ax->x0 - left, (ax->y0 + ax->y1) / 2, ax->axis_label[1], font.label, 90, 0.5, 1, th.ink);
    }
}

static void draw_colorbar(Canvas* c, const Figure* f, const Axes* ax, double s, Theme th) {
    Fonts font = fonts_of(f, s);
    double x0 = ax->bar_x, x1 = x0 + BAR_WIDTH * s;
    const Axis* a = &ax->bar;
    for (int y = (int)floor(ax->y0); y < (int)floor(ax->y1); y++) {
        fill_rect(c, floor(x0), y, floor(x1), y + 1, colormap_at(ax->colormap, (ax->y1 - y - 0.5) / (ax->y1 - ax->y0)), 1);
    }
    for (int i = 0; i < a->ticks.n; i++) {
        double y = ax->y1 - axis_place(a, a->ticks.at[i]) * (ax->y1 - ax->y0);
        fill_hline(c, x1 - 4 * s, x1, y, s, th.ink, 1);
        draw_text(c, x1 + TICK_PAD * s, y, a->ticks.label[i], font.tick, 0, 0, 0.5, th.ink);
    }
    x0 = floor(x0) + 0.5; x1 = floor(x1) + 0.5;
    fill_hline(c, x0 - s / 2, x1 + s / 2, ax->y0, s, th.ink, 1);
    fill_hline(c, x0 - s / 2, x1 + s / 2, ax->y1, s, th.ink, 1);
    fill_vline(c, x0, ax->y0, ax->y1, s, th.ink, 1);
    fill_vline(c, x1, ax->y0, ax->y1, s, th.ink, 1);
    if (a->ticks.note[0]) draw_text(c, x0, ax->y0 - 5 * s, a->ticks.note, font.tick, 0, 0, 1, th.ink);
    if (ax->colorbar_label) draw_text(c, x1 + (TICK_PAD + 8) * s + widest(&a->ticks, font.tick), (ax->y0 + ax->y1) / 2, ax->colorbar_label, font.label, 90, 0.5, 0, th.ink);
}

// How much of the data a rectangle would cover, to find the emptiest corner for the legend.
static int covered(const Axes* ax, double x0, double y0, double x1, double y1) {
    int hits = 0;
#define HIT(X, Y) hits += (X) >= x0 && (X) <= x1 && (Y) >= y0 && (Y) <= y1
    for (int k = 0; k < ax->count; k++) {
        const Artist* a = ax->artists[k];
        if (a->kind == ART_BAR) {
            for (int i = 0; i < a->nx; i++) for (int q = 0; q <= 8; q++) {
                double v = a->z[i] + (a->y[i] - a->z[i]) * q / 8;
                for (int e = -1; e <= 1; e++) {
                    double at = a->x[i] + e * a->c[i] / 2;
                    if (a->horizontal) HIT(px(ax, v), py(ax, at)); else HIT(px(ax, at), py(ax, v));
                }
            }
        } else if (a->kind == ART_LINE || a->kind == ART_SCATTER || a->kind == ART_AREA || a->kind == ART_STEM || a->kind == ART_ERROR) {
            int parts = a->kind == ART_SCATTER || a->nx > 400 ? 1 : 1 + 400 / (a->nx ? a->nx : 1);
            for (int i = 0; i < a->nx; i++) {
                double xa = px(ax, a->x[i]), ya = py(ax, a->y[i]);
                int j = i + 1 < a->nx ? i + 1 : i;
                double xb = px(ax, a->x[j]), yb = py(ax, a->y[j]);
                for (int q = 0; q < parts; q++) HIT(xa + (xb - xa) * q / parts, ya + (yb - ya) * q / parts);
            }
        }
    }
#undef HIT
    return hits;
}

static void draw_legend(Canvas* c, const Figure* f, const Axes* ax, double s, Theme th) {
    double font = f->font * s, row = font * 1.5, pad = 7 * s, w = legend_width(ax, font, s), gap = 10 * s;
    int n = 0;
    for (int i = 0; i < ax->count; i++) n += ax->artists[i]->label && ax->artists[i]->label[0] && ax->artists[i]->kind != ART_TEXT && ax->artists[i]->kind != ART_TEXT3;
    if (n == 0) return;
    double h = n * row + pad * 1.4, left = ax->x0 + gap, right = ax->x1 - gap - w, top = ax->y0 + gap, bottom = ax->y1 - gap - h;
    double x = right, y = top;
    const char* at = ax->legend_at;
    if (legend_outside(ax)) x = ax->x1 + gap + (ax->colorbar ? (BAR_GAP + BAR_WIDTH + TICK_PAD) * s + widest(&ax->bar.ticks, font) : 0);
    else if (at[0] && strcmp(at, "best") != 0) {
        x = strstr(at, "west") ? left : strstr(at, "east") ? right : (left + right) / 2;
        y = strstr(at, "north") ? top : strstr(at, "south") ? bottom : (top + bottom) / 2;
    } else if (!ax->is3d) {
        double spots[4][2] = {{right, top}, {left, top}, {right, bottom}, {left, bottom}};
        int fewest = -1;
        for (int i = 0; i < 4; i++) {
            int hits = covered(ax, spots[i][0], spots[i][1], spots[i][0] + w, spots[i][1] + h);
            if (fewest < 0 || hits < fewest) { fewest = hits; x = spots[i][0]; y = spots[i][1]; }
        }
    }
    x = floor(x); y = floor(y);
    w = floor(w); h = floor(h);
    fill_rect(c, x, y, x + w, y + h, th.paper, 0.9);
    fill_hline(c, x, x + w, y, s, th.ink, 0.5); fill_hline(c, x, x + w, y + h, s, th.ink, 0.5);
    fill_vline(c, x, y, y + h, s, th.ink, 0.5); fill_vline(c, x + w, y, y + h, s, th.ink, 0.5);
    y += pad * 0.7 + row / 2;
    for (int i = 0; i < ax->count; i++) {
        const Artist* a = ax->artists[i];
        if (!a->label || !a->label[0] || a->kind == ART_TEXT || a->kind == ART_TEXT3) continue;
        double x0 = x + pad, x1 = x + pad + 24 * s, mid = (x0 + x1) / 2;
        int mapped;
        mapped_values(a, &mapped);
        Rgb color = mapped ? colormap_at(ax->colormap, 0.5) : a->has_color ? a->color : a->kind == ART_HLINE || a->kind == ART_VLINE ? th.ink : series_color(0);
        bool solid = a->kind == ART_BAR || a->kind == ART_AREA || a->kind == ART_POLYGON || a->kind == ART_BOX || a->kind == ART_SURFACE || a->kind == ART_TRIANGLES || a->kind == ART_BAR3 || a->kind == ART_CONTOURF;
        if (solid) {
            fill_rect(c, x0, y - font * 0.36, x1, y + font * 0.36, color, a->alpha);
        } else {
            Pt p[2] = {{x0, y}, {x1, y}};
            stroke_line(c, p, 2, a->width * s, a->style, s, color, a->alpha);
            draw_marker(c, a->marker, mid, y, fmin(a->size, 9) * s, color, a->has_edge ? a->edge : color, a->hollow, a->alpha, s);
        }
        draw_text(c, x1 + 8 * s, y, a->label, font, 0, 0, 0.5, th.ink);
        y += row;
    }
}

bool draw_figure(Figure* f, unsigned char* rgb, int w, int h) {
    Canvas c;
    if (!canvas_init(&c, rgb, w, h)) return false;
    double s = fmin((double)w / f->width, (double)h / f->height);
    Theme th = theme_of(f);
    Fonts font = fonts_of(f, s);
    layout(f, w, h, s);
    fill_rect(&c, 0, 0, w, h, th.background, 1);
    if (f->title) draw_text(&c, w / 2.0, 12 * s, f->title, font.title * 1.05, 0, 0.5, 0, th.ink);
    for (int i = 0; i < f->count; i++) {
        Axes* ax = f->axes[i];
        if (ax->is3d) {
            draw_axes3d(&c, f, ax, s);
        } else {
            if (!ax->off) fill_rect(&c, ax->x0, ax->y0, ax->x1, ax->y1, th.paper, 1);
            canvas_clip(&c, ax->x0, ax->y0, ax->x1, ax->y1);
            // Images go under the grid, and everything else over it.
            for (int pass = 0; pass < 2; pass++) {
                for (int k = 0; k < ax->count; k++) {
                    const Artist* a = ax->artists[k];
                    bool under = a->kind == ART_IMAGE || a->kind == ART_HEAT || a->kind == ART_CONTOURF;
                    if (under != (pass == 0)) continue;
                    if (a->kind == ART_PIE || a->kind == ART_TEXT) canvas_unclip(&c);
                    draw_artist(&c, f, ax, a, s, th);
                    canvas_clip(&c, ax->x0, ax->y0, ax->x1, ax->y1);
                }
                if (pass == 0 && !ax->off) draw_grid(&c, ax, s, th.ink);
            }
            canvas_unclip(&c);
            if (!ax->off) draw_frame(&c, f, ax, s, th);
        }
        if (ax->colorbar) draw_colorbar(&c, f, ax, s, th);
        if (ax->legend) draw_legend(&c, f, ax, s, th);
        if (ax->title) {
            bool noted = !ax->is3d && !ax->off && ax->axis[1].ticks.note[0] && !ax->axis[1].hidden;
            double y = ax->y0 - 8 * s - (noted ? font.tick * 1.2 : 0);
            draw_text(&c, (ax->x0 + ax->x1) / 2, y, ax->title, font.title, 0, 0.5, 1, th.ink);
        }
    }
    canvas_free(&c);
    return true;
}
