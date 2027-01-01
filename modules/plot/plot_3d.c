// Draws 3D axes. Everything is projected without perspective, so parallel lines stay parallel and
// heights can be compared, into a picture several times larger with the depth of each sample, which
// is then averaged down to smooth the edges.

#include "plot_figure.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y, z; } Vec;
static double dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec cross(Vec a, Vec b) { return (Vec){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static Vec unit(Vec a) { double l = sqrt(dot(a, a)); return l > 0 ? (Vec){a.x / l, a.y / l, a.z / l} : a; }

// Points go from data to the box, which runs from -half to half, and then to the screen.
typedef struct {
    const Axes* ax;
    Vec half;
    Vec right, up, toward;   // The screen's directions, as seen from the box. toward is at the viewer.
    double cx, cy, scale;    // In canvas pixels.
} View;

static View make_view(const Axes* ax) {
    View v;
    double az = ax->azimuth * PI / 180, el = ax->elevation * PI / 180;
    v.ax = ax;
    v.half = (Vec){1, 1, 0.75};
    if (ax->equal) {
        double r[3], most = 0;
        for (int i = 0; i < 3; i++) { r[i] = ax->axis[i].hi - ax->axis[i].lo; most = fmax(most, r[i]); }
        if (most > 0) v.half = (Vec){r[0] / most, r[1] / most, r[2] / most};
    }
    v.right = (Vec){cos(az), sin(az), 0};
    v.toward = (Vec){sin(az) * cos(el), -cos(az) * cos(el), sin(el)};
    v.up = (Vec){-sin(az) * sin(el), cos(az) * sin(el), cos(el)};
    // Sized to fit at every angle, so the box doesn't change size as it turns.
    double w = ax->x1 - ax->x0, h = ax->y1 - ax->y0, wide = hypot(v.half.x, v.half.y), tall = hypot(wide, v.half.z);
    v.scale = fmin(w / (2 * wide), h / (1.95 * tall)) * 0.96 * ax->zoom;
    v.cx = (ax->x0 + ax->x1) / 2;
    v.cy = (ax->y0 + ax->y1) / 2 - h * 0.02;
    return v;
}

static Pt project(const View* v, Vec b) { return (Pt){v->cx + dot(b, v->right) * v->scale, v->cy - dot(b, v->up) * v->scale}; }

static double component(Vec v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
static Vec with(Vec v, int i, double to) { if (i == 0) v.x = to; else if (i == 1) v.y = to; else v.z = to; return v; }

double axis3d_length(const Axes* ax, int axis, double scale) {
    (void)scale;
    View v = make_view(ax);
    Vec along = with((Vec){0, 0, 0}, axis, 2 * component(v.half, axis));
    double length = hypot(dot(along, v.right), dot(along, v.up)) * v.scale;
    return fmax(length * 0.9, 60);   // Labels beside a steep axis can sit closer than ones in a row.
}

static Vec to_box(const View* v, double x, double y, double z) {
    return (Vec){(axis_place(&v->ax->axis[0], x) * 2 - 1) * v->half.x, (axis_place(&v->ax->axis[1], y) * 2 - 1) * v->half.y,
                 (axis_place(&v->ax->axis[2], z) * 2 - 1) * v->half.z};
}

// ---------------------------------------------------------------------------
// The picture being drawn
// ---------------------------------------------------------------------------

typedef struct {
    Vec b;          // In the box, for cutting to its sides.
    double x, y, d; // In samples, and the distance towards the viewer.
    double t;       // Along the colormap.
    double light;
} Vertex;

typedef struct { bool mapped; Rgb color; double alpha; } Paint;
typedef enum { PRIM_TRIANGLE, PRIM_LINE, PRIM_MARKER } PrimKind;
typedef struct {
    PrimKind kind;
    Vertex v[3];
    Paint paint;
    double size;    // A line's width or a marker's size.
    char marker;
    double depth;
} Prim;

typedef struct {
    View view;
    unsigned char* rgb;
    float* depth;
    int w, h, ss;       // In samples; ss of them to a pixel each way.
    int ox, oy;         // The canvas pixel of the first.
    Rgb map[256];
    Prim* later;        // See-through things, drawn from the back once the rest is done.
    int later_n, later_cap;
} Scene;

static void plot_sample(Scene* s, size_t at, double d, Rgb color, double light, double alpha) {
    if (d <= s->depth[at]) return;
    double k = fmin(light, 1), shine = clamp(light - 1, 0, 1);
    double c[3] = {color.r * k, color.g * k, color.b * k};
    unsigned char* p = s->rgb + at * 3;
    for (int i = 0; i < 3; i++) {
        double v = c[i] + (255 - c[i]) * shine;
        p[i] = (unsigned char)(alpha >= 1 ? v + 0.5 : p[i] + (v - p[i]) * alpha + 0.5);
    }
    if (alpha >= 1) s->depth[at] = (float)d;
}

static Rgb sample_color(const Scene* s, const Paint* p, double t) { return p->mapped ? s->map[(int)(clamp(t, 0, 1) * 255 + 0.5)] : p->color; }

static void raster_triangle(Scene* s, const Vertex* v, const Paint* paint) {
    double area = (v[1].x - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (v[1].y - v[0].y);
    if (fabs(area) < 1e-9 || !isfinite(area)) return;
    int y0 = (int)clamp(ceil(fmin(v[0].y, fmin(v[1].y, v[2].y)) - 0.5), 0, s->h), y1 = (int)clamp(floor(fmax(v[0].y, fmax(v[1].y, v[2].y)) - 0.5), -1, s->h - 1);
    for (int y = y0; y <= y1; y++) {
        // Where the row crosses each edge.
        double cy = y + 0.5, lo = INFINITY, hi = -INFINITY;
        for (int i = 0; i < 3; i++) {
            const Vertex *a = &v[i], *b = &v[(i + 1) % 3];
            if ((a->y <= cy) == (b->y <= cy)) continue;
            double x = a->x + (cy - a->y) * (b->x - a->x) / (b->y - a->y);
            lo = fmin(lo, x);
            hi = fmax(hi, x);
        }
        if (!(lo <= hi)) continue;
        int x0 = (int)clamp(ceil(lo - 0.5), 0, s->w), x1 = (int)clamp(ceil(hi - 0.5), 0, s->w);
        for (int x = x0; x < x1; x++) {
            double qx = x + 0.5;
            double w1 = ((qx - v[0].x) * (v[2].y - v[0].y) - (v[2].x - v[0].x) * (cy - v[0].y)) / area;
            double w2 = ((v[1].x - v[0].x) * (cy - v[0].y) - (qx - v[0].x) * (v[1].y - v[0].y)) / area, w0 = 1 - w1 - w2;
            size_t at = (size_t)y * s->w + x;
            double d = v[0].d * w0 + v[1].d * w1 + v[2].d * w2;
            if (d <= s->depth[at]) continue;
            plot_sample(s, at, d, sample_color(s, paint, v[0].t * w0 + v[1].t * w1 + v[2].t * w2), v[0].light * w0 + v[1].light * w1 + v[2].light * w2, paint->alpha);
        }
    }
}

static void raster_line(Scene* s, Vertex a, Vertex b, double width, const Paint* paint) {
    double r = fmax(width, 1) / 2, dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    int y0 = (int)clamp(floor(fmin(a.y, b.y) - r), 0, s->h), y1 = (int)clamp(ceil(fmax(a.y, b.y) + r), 0, s->h);
    for (int y = y0; y < y1; y++) {
        double left = fmin(a.x, b.x) - r, right = fmax(a.x, b.x) + r;
        if (fabs(dy) > 1e-6) {
            double mid = a.x + (y + 0.5 - a.y) * dx / dy, half = r * sqrt(len2) / fabs(dy) + 1;
            left = fmax(left, mid - half);
            right = fmin(right, mid + half);
        }
        int x0 = (int)clamp(floor(left), 0, s->w), x1 = (int)clamp(ceil(right), 0, s->w);
        for (int x = x0; x < x1; x++) {
            double qx = x + 0.5 - a.x, qy = y + 0.5 - a.y, t = len2 > 0 ? clamp((qx * dx + qy * dy) / len2, 0, 1) : 0;
            double ex = qx - dx * t, ey = qy - dy * t;
            if (ex * ex + ey * ey > r * r) continue;
            plot_sample(s, (size_t)y * s->w + x, a.d + (b.d - a.d) * t, sample_color(s, paint, a.t + (b.t - a.t) * t), 1, paint->alpha);
        }
    }
}

static bool in_marker(char m, double x, double y, double line) {   // x and y are -1 to 1 across the marker.
    double ax = fabs(x), ay = fabs(y), r2 = x * x + y * y;
    switch (m) {
        case '.': return r2 <= 0.25;
        case 's': return ax <= 0.85 && ay <= 0.85;
        case 'd': return ax + ay <= 1;
        case '^': return y <= 0.6 && ax * 1.732 <= y + 1;
        case 'v': return y >= -0.6 && ax * 1.732 <= 1 - y;
        case '<': return x <= 0.6 && ay * 1.732 <= x + 1;
        case '>': return x >= -0.6 && ay * 1.732 <= 1 - x;
        case '+': return ax <= line || ay <= line;
        case 'x': return fabs(ax - ay) <= line * 1.4 && r2 <= 1;
        case '*': return r2 <= 1 && (ax <= line || fabs(ay - ax * 0.577) <= line * 1.15);
        case 'p': case 'h': {
            int n = m == 'p' ? 5 : 6;
            double turn = 2 * PI / n, a = fmod(atan2(x, -y) + 4 * PI, turn) - turn / 2, inner = m == 'p' ? 0.45 : 0.6;
            // The edge from a tip to the notch between tips, at this angle.
            double px = cos(turn / 2), py = sin(turn / 2), qx = inner, r = sqrt(r2), ux = cos(fabs(a)), uy = sin(fabs(a));
            double edge = qx * py / (ux * py - uy * (px - qx));
            return r <= edge;
        }
        default: return r2 <= 1;
    }
}

static void raster_marker(Scene* s, const Prim* p) {
    double r = p->size / 2, line = fmax(0.55 * s->ss, 0.5) / r;
    const Vertex* v = &p->v[0];
    Rgb color = sample_color(s, &p->paint, v->t);
    bool solid = p->marker == 'o' || p->marker == 's' || p->marker == 'd';
    int y0 = (int)clamp(floor(v->y - r), 0, s->h), y1 = (int)clamp(ceil(v->y + r), 0, s->h);
    int x0 = (int)clamp(floor(v->x - r), 0, s->w), x1 = (int)clamp(ceil(v->x + r), 0, s->w);
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        double mx = (x + 0.5 - v->x) / r, my = (y + 0.5 - v->y) / r;
        if (!in_marker(p->marker, mx, my, line)) continue;
        // A darker rim keeps overlapping markers apart.
        bool rim = solid && !in_marker(p->marker, mx * (1 + 2 * line), my * (1 + 2 * line), line);
        plot_sample(s, (size_t)y * s->w + x, v->d, color, rim ? 0.72 : 1, p->paint.alpha);
    }
}

static void draw_prim(Scene* s, const Prim* p) {
    if (p->kind == PRIM_TRIANGLE) raster_triangle(s, p->v, &p->paint);
    else if (p->kind == PRIM_LINE) raster_line(s, p->v[0], p->v[1], p->size, &p->paint);
    else raster_marker(s, p);
}

static void emit(Scene* s, Prim p) {
    if (p.paint.alpha >= 1) { draw_prim(s, &p); return; }
    if (s->later_n == s->later_cap) {
        int cap = s->later_cap ? s->later_cap * 2 : 4096;
        Prim* grown = realloc(s->later, cap * sizeof(Prim));
        if (!grown) return;
        s->later = grown;
        s->later_cap = cap;
    }
    int n = p.kind == PRIM_TRIANGLE ? 3 : p.kind == PRIM_LINE ? 2 : 1;
    p.depth = 0;
    for (int i = 0; i < n; i++) p.depth += p.v[i].d / n;
    s->later[s->later_n++] = p;
}

static int back_first(const void* a, const void* b) {
    double x = ((const Prim*)a)->depth, y = ((const Prim*)b)->depth;
    return (x > y) - (x < y);
}

static Vertex vertex(const Scene* s, Vec b, double t, double light) {
    Pt p = project(&s->view, b);
    return (Vertex){b, (p.x - s->ox) * s->ss, (p.y - s->oy) * s->ss, dot(b, s->view.toward), t, light};
}

static bool finite_vec(Vec v) { return isfinite(v.x) && isfinite(v.y) && isfinite(v.z); }

static bool in_box(const View* v, Vec b) {
    return fabs(b.x) <= v->half.x + 1e-6 && fabs(b.y) <= v->half.y + 1e-6 && fabs(b.z) <= v->half.z + 1e-6;
}

static Vertex between(const Scene* s, const Vertex* a, const Vertex* b, double t) {
    Vec p = {a->b.x + (b->b.x - a->b.x) * t, a->b.y + (b->b.y - a->b.y) * t, a->b.z + (b->b.z - a->b.z) * t};
    return vertex(s, p, a->t + (b->t - a->t) * t, a->light + (b->light - a->light) * t);
}

// Adds a triangle, cut to the sides of the box.
static void triangle(Scene* s, Vertex a, Vertex b, Vertex c, Paint paint) {
    Prim p = {.kind = PRIM_TRIANGLE, .paint = paint};
    if (!finite_vec(a.b) || !finite_vec(b.b) || !finite_vec(c.b)) return;
    if (in_box(&s->view, a.b) && in_box(&s->view, b.b) && in_box(&s->view, c.b)) {
        p.v[0] = a; p.v[1] = b; p.v[2] = c;
        emit(s, p);
        return;
    }
    Vertex in[16] = {a, b, c}, out[16];
    int n = 3;
    for (int side = 0; side < 6 && n > 0; side++) {
        double sign = side & 1 ? -1 : 1, limit = component(s->view.half, side / 2);
        int m = 0;
        for (int i = 0; i < n; i++) {
            const Vertex *u = &in[i], *w = &in[(i + 1) % n];
            double du = limit - sign * component(u->b, side / 2), dw = limit - sign * component(w->b, side / 2);
            if (du >= 0) out[m++] = *u;
            if ((du >= 0) != (dw >= 0)) out[m++] = between(s, u, w, du / (du - dw));
        }
        memcpy(in, out, m * sizeof(Vertex));
        n = m;
    }
    for (int i = 1; i + 1 < n; i++) { p.v[0] = in[0]; p.v[1] = in[i]; p.v[2] = in[i + 1]; emit(s, p); }
}

static void line(Scene* s, Vertex a, Vertex b, double width, Paint paint, double lift) {
    if (!finite_vec(a.b) || !finite_vec(b.b)) return;
    for (int side = 0; side < 6; side++) {
        double sign = side & 1 ? -1 : 1, limit = component(s->view.half, side / 2) + 1e-6;
        double da = limit - sign * component(a.b, side / 2), db = limit - sign * component(b.b, side / 2);
        if (da < 0 && db < 0) return;
        if (da < 0) a = between(s, &a, &b, da / (da - db));
        else if (db < 0) b = between(s, &a, &b, da / (da - db));
    }
    a.d += lift;   // Keeps lines on a surface in front of it.
    b.d += lift;
    Prim p = {.kind = PRIM_LINE, .paint = paint, .size = width, .v = {a, b}};
    emit(s, p);
}

static double lighting(const View* v, Vec normal) {
    Vec n = unit(normal);
    if (dot(n, n) < 0.5) return 1;
    if (dot(n, v->toward) < 0) n = (Vec){-n.x, -n.y, -n.z};   // Both sides are lit.
    Vec l = unit((Vec){v->toward.x * 0.8 + v->up.x * 0.5 - v->right.x * 0.35, v->toward.y * 0.8 + v->up.y * 0.5 - v->right.y * 0.35,
                       v->toward.z * 0.8 + v->up.z * 0.5 - v->right.z * 0.35});
    Vec h = unit((Vec){l.x + v->toward.x, l.y + v->toward.y, l.z + v->toward.z});
    double shine = pow(fmax(dot(n, h), 0), 40);
    return 0.35 + 0.65 * fmax(dot(n, l), 0) + 0.3 * shine;
}

// ---------------------------------------------------------------------------
// Artists
// ---------------------------------------------------------------------------

static double unmix(double v, double lo, double hi) { return clamp((v - lo) / (hi - lo), 0, 1); }

static void draw_surface(Scene* s, const Artist* a, double lo, double hi, double width, Theme th) {
    int cols = a->cols, rows = a->rows, n = cols * rows;
    Vertex* v = malloc(n * sizeof(Vertex));
    if (!v) return;
    for (int i = 0; i < n; i++) v[i] = vertex(s, to_box(&s->view, a->x[i], a->y[i], a->z[i]), isfinite(a->c[i]) ? unmix(a->c[i], lo, hi) : NAN, 1);
    if (a->lit) {
        for (int j = 0; j < rows; j++) for (int i = 0; i < cols; i++) {
            Vec l = v[j * cols + (i > 0 ? i - 1 : i)].b, r = v[j * cols + (i + 1 < cols ? i + 1 : i)].b;
            Vec d = v[(j > 0 ? j - 1 : j) * cols + i].b, u = v[(j + 1 < rows ? j + 1 : j) * cols + i].b;
            v[j * cols + i].light = lighting(&s->view, cross((Vec){r.x - l.x, r.y - l.y, r.z - l.z}, (Vec){u.x - d.x, u.y - d.y, u.z - d.z}));
        }
    }
    // Mesh lines turn a fine surface black, so they're left off once cells are only a few pixels.
    bool fine = s->view.scale * 2 / (cols > rows ? cols : rows) < 4.5 * fmax(1, width / s->ss);
    Shading shading = a->shading != SHADE_AUTO ? a->shading : fine || a->lit ? SHADE_INTERP : SHADE_FACETED;
    Paint paint = {!a->has_color, a->color, a->alpha};
    for (int j = 0; j + 1 < rows && !a->wire; j++) for (int i = 0; i + 1 < cols; i++) {
        Vertex q[4] = {v[j * cols + i], v[j * cols + i + 1], v[(j + 1) * cols + i + 1], v[(j + 1) * cols + i]};
        if (!isfinite(q[0].t) || !isfinite(q[1].t) || !isfinite(q[2].t) || !isfinite(q[3].t)) continue;
        if (shading != SHADE_INTERP) for (int k = 0; k < 4; k++) q[k].t = (v[j * cols + i].t + v[j * cols + i + 1].t + v[(j + 1) * cols + i + 1].t + v[(j + 1) * cols + i].t) / 4;
        triangle(s, q[0], q[1], q[2], paint);
        triangle(s, q[0], q[2], q[3], paint);
    }
    if (a->wire) {
        // The cells hide what's behind them, as they would in a faceted surface.
        Paint back = {false, th.background, 1};
        for (int j = 0; j + 1 < rows && a->alpha >= 1; j++) for (int i = 0; i + 1 < cols; i++) {
            triangle(s, v[j * cols + i], v[j * cols + i + 1], v[(j + 1) * cols + i + 1], back);
            triangle(s, v[j * cols + i], v[(j + 1) * cols + i + 1], v[(j + 1) * cols + i], back);
        }
    }
    if (a->wire || shading == SHADE_FACETED) {
        Paint edge = a->wire ? paint : (Paint){false, a->has_edge ? a->edge : (Rgb){25, 25, 25}, a->alpha};
        if (a->wire && a->has_edge) edge = (Paint){false, a->edge, a->alpha};
        for (int j = 0; j < rows; j++) for (int i = 0; i < cols; i++) {
            const Vertex* p = &v[j * cols + i];
            if (i + 1 < cols) line(s, p[0], p[1], a->width * width, edge, 0.006);
            if (j + 1 < rows) line(s, p[0], p[cols], a->width * width, edge, 0.006);
        }
    }
    free(v);
}

static void draw_block(Scene* s, const double* lo, const double* hi, double t, Paint paint, double width) {
    static const int face[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    static const Vec normal[6] = {{0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
    Vec b[8];
    for (int i = 0; i < 8; i++) b[i] = to_box(&s->view, i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2]);
    for (int f = 0; f < 6; f++) {
        if (dot(normal[f], s->view.toward) <= 0) continue;
        Vertex v[4];
        double light = f == 1 ? 1 : 0.62 + 0.3 * fabs(dot(normal[f], s->view.toward));
        for (int i = 0; i < 4; i++) v[i] = vertex(s, b[face[f][i]], t, light);
        triangle(s, v[0], v[1], v[2], paint);
        triangle(s, v[0], v[2], v[3], paint);
        for (int i = 0; i < 4; i++) line(s, v[i], v[(i + 1) % 4], width, (Paint){false, {30, 30, 30}, paint.alpha}, 0.003);
    }
}

static void dashed_line(Scene* s, const Vertex* v, int n, double width, LineStyle style, double scale, Paint paint) {
    if (style == LINE_NONE) return;
    static const double patterns[][4] = {{0}, {0}, {6, 4, 6, 4}, {1, 2.2, 1, 2.2}, {7, 3, 1.2, 3}};
    int part = 0;
    double left = patterns[style][0] * scale;
    for (int i = 0; i + 1 < n; i++) {
        if (!finite_vec(v[i].b) || !finite_vec(v[i + 1].b)) continue;
        if (style == LINE_SOLID) { line(s, v[i], v[i + 1], width, paint, 0.002); continue; }
        double len = hypot(v[i + 1].x - v[i].x, v[i + 1].y - v[i].y), at = 0;
        while (at < len) {
            double step = fmin(left, len - at);
            if (part % 2 == 0) line(s, between(s, &v[i], &v[i + 1], at / len), between(s, &v[i], &v[i + 1], (at + step) / len), width, paint, 0.002);
            at += step;
            left -= step;
            if (left <= 1e-9) { part = (part + 1) % 4; left = patterns[style][part] * scale; }
        }
    }
}

static double voxel(const Artist* a, double x, double y, double z) {
    int i = (int)x, j = (int)y, k = (int)z;
    if (i > a->cols - 2) i = a->cols - 2;
    if (j > a->rows - 2) j = a->rows - 2;
    if (k > a->layers - 2) k = a->layers - 2;
    x -= i; y -= j; z -= k;
    const double* v = a->c + i + (size_t)a->cols * (j + (size_t)a->rows * k);
    int sy = a->cols, sz = a->cols * a->rows;
    double low = (v[0] * (1 - x) + v[1] * x) * (1 - y) + (v[sy] * (1 - x) + v[sy + 1] * x) * y;
    double high = (v[sz] * (1 - x) + v[sz + 1] * x) * (1 - y) + (v[sz + sy] * (1 - x) + v[sz + sy + 1] * x) * y;
    return low * (1 - z) + high * z;
}

// Follows a ray through the volume for each pixel, adding up colour until nothing behind would show.
static void draw_volume(Scene* s, const Artist* a, double lo, double hi, bool fast) {
    const View* v = &s->view;
    int block = s->ss * (fast ? 2 : 1), size[3] = {a->cols, a->rows, a->layers};
    Vec corner0 = to_box(v, 1, 1, 1), corner1 = to_box(v, size[0], size[1], size[2]);
    double longest = 0, lo_b[3], hi_b[3], per[3];
    for (int i = 0; i < 3; i++) {
        double p = component(corner0, i), q = component(corner1, i), h = component(v->half, i);
        per[i] = (size[i] - 1) / (q - p);   // Cells for each unit of the box; negative if reversed.
        lo_b[i] = fmax(fmin(p, q), -h);
        hi_b[i] = fmin(fmax(p, q), h);
        longest = fmax(longest, fabs(per[i]));
    }
    double step = (fast ? 1.6 : 0.7) / longest, threshold = a->param[1];
    // Opacity is for crossing the whole box, whatever the number of voxels.
    double density = a->param[0] * 5.0 * step * a->alpha;
    for (int y = 0; y < s->h; y += block) for (int x = 0; x < s->w; x += block) {
        int mx = x + block / 2 < s->w ? x + block / 2 : s->w - 1, my = y + block / 2 < s->h ? y + block / 2 : s->h - 1;
        double sx = ((x + block / 2.0) / s->ss + s->ox - v->cx) / v->scale, sy = -((y + block / 2.0) / s->ss + s->oy - v->cy) / v->scale;
        Vec o = {v->right.x * sx + v->up.x * sy, v->right.y * sx + v->up.y * sy, v->right.z * sx + v->up.z * sy};
        double enter = -INFINITY, leave = INFINITY;   // As depths. The ray starts at the largest.
        for (int i = 0; i < 3; i++) {
            double d = component(v->toward, i), from = component(o, i);
            if (fabs(d) < 1e-9) { if (from < lo_b[i] || from > hi_b[i]) leave = -INFINITY; continue; }
            double p = (lo_b[i] - from) / d, q = (hi_b[i] - from) / d;
            enter = fmax(enter, fmin(p, q));
            leave = fmin(leave, fmax(p, q));
        }
        enter = fmax(enter, s->depth[(size_t)my * s->w + mx]);
        if (!(leave > enter)) continue;
        double sum[3] = {0}, seen = 0, brightest = -1;
        // Starting each ray at a different point hides the steps.
        double jitter = ((mx / block * 7 + my / block * 13) % 16) / 16.0;
        for (double d = leave - step * jitter; d > enter && seen < 0.985; d -= step) {
            double q[3];
            for (int i = 0; i < 3; i++) q[i] = clamp((component(o, i) + component(v->toward, i) * d - component(corner0, i)) * per[i], 0, size[i] - 1);
            double value = voxel(a, q[0], q[1], q[2]);
            if (!isfinite(value)) continue;
            double t = unmix(value, lo, hi);
            if (a->mip) { brightest = fmax(brightest, t); continue; }
            if (t <= threshold) continue;
            double strength = (t - threshold) / (1 - threshold + 1e-9), alpha = 1 - exp(-density * strength * strength * 2);
            Rgb c = s->map[(int)(t * 255 + 0.5)];
            sum[0] += (1 - seen) * alpha * c.r;
            sum[1] += (1 - seen) * alpha * c.g;
            sum[2] += (1 - seen) * alpha * c.b;
            seen += (1 - seen) * alpha;
        }
        if (a->mip) {
            if (brightest <= threshold) continue;
            Rgb c = s->map[(int)(brightest * 255 + 0.5)];
            seen = clamp(brightest * 1.5 * a->param[0], 0, 1) * a->alpha;
            sum[0] = c.r * seen; sum[1] = c.g * seen; sum[2] = c.b * seen;
        }
        if (seen <= 0) continue;
        for (int j = y; j < y + block && j < s->h; j++) for (int i = x; i < x + block && i < s->w; i++) {
            unsigned char* p = s->rgb + ((size_t)j * s->w + i) * 3;
            for (int k = 0; k < 3; k++) p[k] = (unsigned char)clamp(p[k] * (1 - seen) + sum[k] + 0.5, 0, 255);
        }
    }
}

static void draw_artist3(Scene* s, const Artist* a, double lo, double hi, double scale, Theme th) {
    double px = scale * s->ss;
    Paint paint = {false, artist_color(a), a->alpha};
    switch (a->kind) {
        case ART_LINE3: case ART_SCATTER3: {
            Vertex* v = malloc((a->nx ? a->nx : 1) * sizeof(Vertex));
            if (!v) return;
            for (int i = 0; i < a->nx; i++) v[i] = vertex(s, to_box(&s->view, a->x[i], a->y[i], a->z[i]), a->nc ? (isfinite(a->c[i]) ? unmix(a->c[i], lo, hi) : NAN) : 0, 1);
            if (a->kind == ART_LINE3) dashed_line(s, v, a->nx, a->width * px, a->style, px * fmax(1, a->width), paint);
            paint.mapped = a->nc > 0;
            for (int i = 0; i < a->nx && a->marker; i++) {
                if (!finite_vec(v[i].b) || !in_box(&s->view, v[i].b) || !isfinite(v[i].t)) continue;
                Prim p = {.kind = PRIM_MARKER, .paint = paint, .size = a->size * px, .marker = a->marker, .v = {v[i]}};
                p.v[0].d += 0.004;
                emit(s, p);
            }
            free(v);
            break;
        }
        case ART_SEGMENTS3:
            paint.mapped = !a->has_color;
            for (int i = 0; i + 1 < a->nx; i += 2) {
                double t = unmix(a->z[i], lo, hi);
                line(s, vertex(s, to_box(&s->view, a->x[i], a->y[i], a->z[i]), t, 1), vertex(s, to_box(&s->view, a->x[i + 1], a->y[i + 1], a->z[i + 1]), t, 1), a->width * px, paint, 0);
            }
            break;
        case ART_SURFACE: draw_surface(s, a, lo, hi, px, th); break;
        case ART_TRIANGLES: {
            // Normals are in data units, so stretch them the opposite way to the points.
            double k[3];
            for (int i = 0; i < 3; i++) k[i] = (s->view.ax->axis[i].hi - s->view.ax->axis[i].lo) / (2 * component(s->view.half, i)) * (s->view.ax->axis[i].reversed ? -1 : 1);
            for (int i = 0; i + 2 < a->nx; i += 3) {
                Vertex v[3];
                for (int q = 0; q < 3; q++) {
                    const double *p = a->x + (i + q) * 3, *n = a->y + (i + q) * 3;
                    Vec normal = {n[0] * k[0], n[1] * k[1], n[2] * k[2]};
                    v[q] = vertex(s, to_box(&s->view, p[0], p[1], p[2]), 0, a->lit ? lighting(&s->view, normal) : 1);
                }
                triangle(s, v[0], v[1], v[2], paint);
            }
            break;
        }
        case ART_BAR3:
            paint.mapped = a->nc > 0;
            for (int i = 0; i < a->nz; i++) {
                if (!isfinite(a->z[i])) continue;
                double x = i % a->cols + 1, y = i / a->cols + 1, half = a->param[0] / 2;
                double from[3] = {x - half, y - half, fmin(0, a->z[i])}, to[3] = {x + half, y + half, fmax(0, a->z[i])};
                draw_block(s, from, to, a->nc ? unmix(a->z[i], lo, hi) : 0, paint, a->width * px);
            }
            break;
        default: break;
    }
}

// ---------------------------------------------------------------------------
// The box
// ---------------------------------------------------------------------------

// For each axis, the walls facing away from the viewer: -1 or 1.
static double far_side(const View* v, int axis) { return component(v->toward, axis) > 0 ? -1 : 1; }

static void draw_walls(Canvas* c, const View* v, double s, Theme th, Rgb ink) {
    for (int w = 0; w < 3; w++) {
        int i = (w + 1) % 3, j = (w + 2) % 3;
        if (fabs(component(v->toward, w)) < 0.01) continue;   // Edge on.
        Vec base = with((Vec){0, 0, 0}, w, far_side(v, w) * component(v->half, w));
        Pt p[5];
        for (int k = 0; k < 5; k++) {
            double a = (k % 4 == 1 || k % 4 == 2) ? 1 : -1, b = k % 4 >= 2 ? 1 : -1;
            p[k] = project(v, with(with(base, i, a * component(v->half, i)), j, b * component(v->half, j)));
        }
        fill_polygon(c, p, 4, th.pane, 1);
        for (int q = 0; q < 2 && v->ax->grid; q++) {
            int along = q ? j : i, other = q ? i : j;
            const Axis* a = &v->ax->axis[along];
            if (a->hidden) continue;
            for (int k = 0; k < a->ticks.n; k++) {
                Vec b = with(base, along, (axis_place(a, a->ticks.at[k]) * 2 - 1) * component(v->half, along));
                Pt l[2] = {project(v, with(b, other, -component(v->half, other))), project(v, with(b, other, component(v->half, other)))};
                stroke_line(c, l, 2, s, LINE_SOLID, s, ink, 0.16);
            }
        }
        stroke_line(c, p, 5, s, LINE_SOLID, s, ink, 0.3);
    }
}

static void draw_axis3(Canvas* c, const Figure* f, const View* v, int axis, double s, Theme th) {
    const Axes* ax = v->ax;
    const Axis* a = &ax->axis[axis];
    double font = f->font * s;
    // Of the four edges along this axis, label the lowest on screen, or the leftmost for z.
    Vec best = {0, 0, 0};
    double score = -INFINITY;
    int i = (axis + 1) % 3, j = (axis + 2) % 3;
    for (int k = 0; k < 4; k++) {
        double si = k & 1 ? 1 : -1, sj = k & 2 ? 1 : -1;
        Vec e = with(with((Vec){0, 0, 0}, i, si * component(v->half, i)), j, sj * component(v->half, j));
        if (axis != 2 && e.z > 0) continue;
        Pt p = project(v, e);
        double rank = axis == 2 ? -p.x : p.y;
        if (rank > score + 1e-9) { score = rank; best = e; }
    }
    Vec end0 = with(best, axis, -component(v->half, axis)), end1 = with(best, axis, component(v->half, axis));
    Pt p0 = project(v, end0), p1 = project(v, end1);
    double length = hypot(p1.x - p0.x, p1.y - p0.y);
    if (length < 25 * s) return;   // Looking along it.
    stroke_line(c, (Pt[]){p0, p1}, 2, s, LINE_SOLID, s, th.ink, 1);
    if (a->hidden) return;
    // Outwards is at right angles to the axis, away from the middle.
    double ox = (p1.y - p0.y) / length, oy = -(p1.x - p0.x) / length, mx = (p0.x + p1.x) / 2, my = (p0.y + p1.y) / 2;
    if ((mx - v->cx) * ox + (my - v->cy) * oy < 0) { ox = -ox; oy = -oy; }
    double most = 0;
    for (int k = 0; k < a->ticks.n; k++) {
        Pt p = project(v, with(best, axis, (axis_place(a, a->ticks.at[k]) * 2 - 1) * component(v->half, axis)));
        stroke_line(c, (Pt[]){p, {p.x + ox * 5 * s, p.y + oy * 5 * s}}, 2, s, LINE_SOLID, s, th.ink, 1);
        draw_text(c, p.x + ox * 10 * s, p.y + oy * 10 * s, a->ticks.label[k], font, 0, clamp(0.5 - ox * 1.5, 0, 1), (1 - oy) / 2, th.ink);
        most = fmax(most, text_width(a->ticks.label[k], font));
    }
    const char *name = ax->axis_label[axis] ? ax->axis_label[axis] : "", *note = a->ticks.note;
    if (!name[0] && !note[0]) return;
    char text[256];
    snprintf(text, sizeof(text), note[0] && name[0] ? "%s (%s)" : "%s%s", name, note);
    double away = 20 * s + most * fabs(ox) + font * fabs(oy);
    if (axis == 2) draw_text(c, mx + ox * (away - 4 * s), my, text, font * 1.1, 90, 0.5, ox < 0 ? 1 : 0, th.ink);
    else draw_text(c, mx + ox * away, my + oy * away, text, font * 1.1, 0, clamp(0.5 - ox * 1.5, 0, 1), (1 - oy) / 2, th.ink);
}

void draw_axes3d(Canvas* c, Figure* f, Axes* ax, double scale) {
    Theme th = theme_of(f);
    View v = make_view(ax);
    canvas_clip(c, ax->x0 - 7 * scale, ax->y0, ax->x1 + 7 * scale, ax->y1 + 7 * scale);
    if (!ax->off) draw_walls(c, &v, scale, th, th.ink);

    Scene s = {.view = v, .ss = f->dragging ? 1 : f->quality};
    // Only the part of the axes the box can reach.
    double wide = hypot(v.half.x, v.half.y), rx = wide * v.scale + 20 * scale, ry = hypot(wide, v.half.z) * v.scale + 20 * scale;
    s.ox = (int)clamp(floor(v.cx - rx), c->clip.x0, c->clip.x1);
    s.oy = (int)clamp(floor(v.cy - ry), c->clip.y0, c->clip.y1);
    int pw = (int)clamp(ceil(v.cx + rx), c->clip.x0, c->clip.x1) - s.ox, ph = (int)clamp(ceil(v.cy + ry), c->clip.y0, c->clip.y1) - s.oy;
    s.w = pw * s.ss;
    s.h = ph * s.ss;
    size_t n = (size_t)s.w * s.h;
    s.rgb = malloc(n * 3 + 1);
    s.depth = malloc((n + 1) * sizeof(float));
    if (s.rgb && s.depth && n > 0) {
        for (int y = 0; y < s.h; y++) for (int x = 0; x < s.w; x++) {
            size_t at = (size_t)y * s.w + x;
            memcpy(s.rgb + at * 3, c->rgb + ((size_t)(s.oy + y / s.ss) * c->w + s.ox + x / s.ss) * 3, 3);
            s.depth[at] = -INFINITY;
        }
        for (int i = 0; i < 256; i++) s.map[i] = colormap_at(ax->colormap, i / 255.0);
        double lo, hi;
        color_range(ax, &lo, &hi);
        for (int i = 0; i < ax->count; i++) draw_artist3(&s, ax->artists[i], lo, hi, scale, th);
        for (int i = 0; i < ax->count; i++) if (ax->artists[i]->kind == ART_VOLUME) draw_volume(&s, ax->artists[i], lo, hi, f->dragging);
        if (s.later) qsort(s.later, s.later_n, sizeof(Prim), back_first);
        for (int i = 0; i < s.later_n; i++) draw_prim(&s, &s.later[i]);

        int per = s.ss * s.ss;
        for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) {
            int sum[3] = {0};
            for (int j = 0; j < s.ss; j++) for (int i = 0; i < s.ss; i++) {
                const unsigned char* p = s.rgb + ((size_t)(y * s.ss + j) * s.w + x * s.ss + i) * 3;
                for (int k = 0; k < 3; k++) sum[k] += p[k];
            }
            unsigned char* out = c->rgb + ((size_t)(s.oy + y) * c->w + s.ox + x) * 3;
            for (int k = 0; k < 3; k++) out[k] = (unsigned char)((sum[k] + per / 2) / per);
        }
    }
    free(s.rgb);
    free(s.depth);
    free(s.later);

    for (int i = 0; i < ax->count; i++) {
        const Artist* a = ax->artists[i];
        if (a->kind != ART_TEXT3) continue;
        Pt p = project(&v, to_box(&v, a->x[0], a->x[1], a->x[2]));
        if (isfinite(p.x) && isfinite(p.y)) draw_text(c, p.x, p.y, a->label, a->size * scale * f->font / 12, 0, 0, 0.5, a->has_color ? a->color : th.ink);
    }
    canvas_unclip(c);
    for (int i = 0; i < 3 && !ax->off; i++) draw_axis3(c, f, &v, i, scale, th);
}
