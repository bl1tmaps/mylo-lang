#include "plot_raster.h"
#include "plot_font.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

bool canvas_init(Canvas* c, unsigned char* rgb, int w, int h) {
    memset(c, 0, sizeof(*c));
    c->rgb = rgb;
    c->w = w;
    c->h = h;
    canvas_unclip(c);
    c->mask = calloc((size_t)w * h, 1);
    return c->mask != NULL;
}

void canvas_free(Canvas* c) {
    free(c->mask);
    free(c->area);
    free(c->pts);
    free(c->tmp);
    memset(c, 0, sizeof(*c));
}

void canvas_clip(Canvas* c, double x0, double y0, double x1, double y1) {
    c->clip.x0 = (int)clampd(floor(x0 + 0.5), 0, c->w);
    c->clip.y0 = (int)clampd(floor(y0 + 0.5), 0, c->h);
    c->clip.x1 = (int)clampd(floor(x1 + 0.5), 0, c->w);
    c->clip.y1 = (int)clampd(floor(y1 + 0.5), 0, c->h);
}

void canvas_unclip(Canvas* c) { c->clip = (Clip){0, 0, c->w, c->h}; }

static void blend(unsigned char* p, Rgb color, double a) {
    int k = (int)(a * 256.0 + 0.5);
    p[0] = (unsigned char)(p[0] + (((int)color.r - p[0]) * k) / 256);
    p[1] = (unsigned char)(p[1] + (((int)color.g - p[1]) * k) / 256);
    p[2] = (unsigned char)(p[2] + (((int)color.b - p[2]) * k) / 256);
}

// ---------------------------------------------------------------------------
// Filled shapes
// ---------------------------------------------------------------------------

void fill_rect(Canvas* c, double x0, double y0, double x1, double y1, Rgb color, double alpha) {
    if (x1 < x0) { double t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { double t = y0; y0 = y1; y1 = t; }
    x0 = clampd(x0, c->clip.x0, c->clip.x1); x1 = clampd(x1, c->clip.x0, c->clip.x1);
    y0 = clampd(y0, c->clip.y0, c->clip.y1); y1 = clampd(y1, c->clip.y0, c->clip.y1);
    if (!(x1 > x0) || !(y1 > y0)) return;
    for (int y = (int)y0; y < (int)ceil(y1); y++) {
        double cy = fmin(y + 1, y1) - fmax(y, y0);
        unsigned char* row = c->rgb + ((size_t)y * c->w) * 3;
        for (int x = (int)x0; x < (int)ceil(x1); x++) {
            double cov = cy * (fmin(x + 1, x1) - fmax(x, x0)) * alpha;
            if (cov >= 0.999) { row[x * 3] = color.r; row[x * 3 + 1] = color.g; row[x * 3 + 2] = color.b; }
            else blend(row + x * 3, color, cov);
        }
    }
}

static double snapped_width(double width) { return fmax(1.0, floor(width + 0.5)); }

void fill_hline(Canvas* c, double x0, double x1, double y, double width, Rgb color, double alpha) {
    double w = snapped_width(width), top = floor(y - w / 2 + 0.5);
    fill_rect(c, floor(x0 + 0.5), top, floor(x1 + 0.5), top + w, color, alpha);
}

void fill_vline(Canvas* c, double x, double y0, double y1, double width, Rgb color, double alpha) {
    double w = snapped_width(width), left = floor(x - w / 2 + 0.5);
    fill_rect(c, left, floor(y0 + 0.5), left + w, floor(y1 + 0.5), color, alpha);
}

static bool reserve(Pt** buf, int* cap, int n) {
    if (n <= *cap) return true;
    int grown = n + n / 2 + 64;
    Pt* p = realloc(*buf, (size_t)grown * sizeof(Pt));
    if (!p) return false;
    *buf = p;
    *cap = grown;
    return true;
}

// Sutherland-Hodgman against one edge: side 0 is x >= v, 1 is x <= v, 2 is y >= v and 3 is y <= v.
static int clip_edge(const Pt* in, int n, Pt* out, int side, double v) {
    int m = 0;
    for (int i = 0; i < n; i++) {
        Pt a = in[i], b = in[(i + 1) % n];
        double da = side < 2 ? a.x - v : a.y - v, db = side < 2 ? b.x - v : b.y - v;
        if (side & 1) { da = -da; db = -db; }
        if (da >= 0) out[m++] = a;
        if ((da >= 0) != (db >= 0)) {
            double t = da / (da - db);
            out[m++] = (Pt){a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
        }
    }
    return m;
}

// Adds an edge's signed coverage to the accumulation buffer, which fill_path() sums along each row.
static void add_edge(float* area, int w, int h, Pt a, Pt b) {
    if (a.y == b.y) return;
    double dir = 1;
    if (a.y > b.y) { Pt t = a; a = b; b = t; dir = -1; }
    double dxdy = (b.x - a.x) / (b.y - a.y), x = a.x;
    int first = (int)a.y, last = (int)ceil(b.y);
    if (last > h) last = h;
    for (int y = first; y < last; y++) {
        float* row = area + (size_t)y * w;
        double dy = fmin(y + 1, b.y) - fmax(y, a.y);
        double next = clampd(x + dxdy * dy, 0, w - 2);
        double d = dy * dir, x0 = fmin(x, next), x1 = fmax(x, next);
        int i0 = (int)x0, i1 = (int)ceil(x1);
        if (i1 <= i0 + 1) {
            double mid = 0.5 * (x0 + x1) - i0;
            row[i0] += (float)(d * (1 - mid));
            row[i0 + 1] += (float)(d * mid);
        } else {
            double s = 1 / (x1 - x0), f0 = x0 - i0, f1 = x1 - i1 + 1;
            double a0 = 0.5 * s * (1 - f0) * (1 - f0), am = 0.5 * s * f1 * f1;
            row[i0] += (float)(d * a0);
            if (i1 == i0 + 2) {
                row[i0 + 1] += (float)(d * (1 - a0 - am));
            } else {
                double a1 = s * (1.5 - f0);
                row[i0 + 1] += (float)(d * (a1 - a0));
                for (int i = i0 + 2; i < i1 - 1; i++) row[i] += (float)(d * s);
                row[i1 - 1] += (float)(d * (1 - (a1 + (i1 - i0 - 3) * s) - am));
            }
            row[i1] += (float)(d * am);
        }
        x = next;
    }
}

void fill_path(Canvas* c, const Pt* pts, const int* counts, int contours, Rgb color, double alpha) {
    int total = 0;
    double minx = INFINITY, miny = INFINITY, maxx = -INFINITY, maxy = -INFINITY;
    for (int k = 0; k < contours; k++) total += counts[k];
    for (int i = 0; i < total; i++) {
        if (!isfinite(pts[i].x) || !isfinite(pts[i].y)) return;
        minx = fmin(minx, pts[i].x); maxx = fmax(maxx, pts[i].x);
        miny = fmin(miny, pts[i].y); maxy = fmax(maxy, pts[i].y);
    }
    int x0 = (int)clampd(floor(minx), c->clip.x0, c->clip.x1), x1 = (int)clampd(ceil(maxx), c->clip.x0, c->clip.x1);
    int y0 = (int)clampd(floor(miny), c->clip.y0, c->clip.y1), y1 = (int)clampd(ceil(maxy), c->clip.y0, c->clip.y1);
    if (x1 <= x0 || y1 <= y0) return;

    int w = x1 - x0 + 2, h = y1 - y0;
    if (w * h > c->area_size) {
        float* grown = realloc(c->area, (size_t)w * h * sizeof(float));
        if (!grown) return;
        c->area = grown;
        c->area_size = w * h;
    }
    memset(c->area, 0, (size_t)w * h * sizeof(float));

    for (int k = 0; k < contours; pts += counts[k], k++) {
        int n = counts[k];
        if (n < 3) continue;
        // Clipping can add a point per edge crossed, which is at most one per existing edge per side.
        if (!reserve(&c->pts, &c->pts_cap, n * 8 + 32) || !reserve(&c->tmp, &c->tmp_cap, n * 8 + 32)) return;
        bool inside = minx >= x0 && maxx <= x1 && miny >= y0 && maxy <= y1;
        if (inside) {
            memcpy(c->pts, pts, n * sizeof(Pt));
        } else {
            n = clip_edge(pts, n, c->tmp, 0, x0);
            n = clip_edge(c->tmp, n, c->pts, 1, x1);
            n = clip_edge(c->pts, n, c->tmp, 2, y0);
            n = clip_edge(c->tmp, n, c->pts, 3, y1);
        }
        for (int i = 0; i < n; i++) {
            Pt a = c->pts[i], b = c->pts[(i + 1) % n];
            a.x = clampd(a.x - x0, 0, w - 2); b.x = clampd(b.x - x0, 0, w - 2);
            a.y = clampd(a.y - y0, 0, h); b.y = clampd(b.y - y0, 0, h);
            add_edge(c->area, w, h, a, b);
        }
    }
    for (int y = 0; y < h; y++) {
        float sum = 0, *row = c->area + (size_t)y * w;
        unsigned char* p = c->rgb + ((size_t)(y + y0) * c->w + x0) * 3;
        for (int x = 0; x < x1 - x0; x++, p += 3) {
            sum += row[x];
            double cov = fmin(fabs(sum), 1.0);
            if (cov > 0.002) blend(p, color, cov * alpha);
        }
    }
}

void fill_polygon(Canvas* c, const Pt* pts, int n, Rgb color, double alpha) { fill_path(c, pts, &n, 1, color, alpha); }

static void ring(Canvas* c, double x, double y, double inner, double outer, Rgb color, double alpha) {
    if (!isfinite(x) || !isfinite(y)) return;
    int x0 = (int)clampd(floor(x - outer - 1), c->clip.x0, c->clip.x1), x1 = (int)clampd(ceil(x + outer + 1), c->clip.x0, c->clip.x1);
    int y0 = (int)clampd(floor(y - outer - 1), c->clip.y0, c->clip.y1), y1 = (int)clampd(ceil(y + outer + 1), c->clip.y0, c->clip.y1);
    for (int j = y0; j < y1; j++) {
        for (int i = x0; i < x1; i++) {
            double d = hypot(i + 0.5 - x, j + 0.5 - y);
            double cov = clampd(outer + 0.5 - d, 0, 1);
            if (inner > 0) cov = fmin(cov, clampd(d - inner + 0.5, 0, 1));
            if (cov > 0) blend(c->rgb + ((size_t)j * c->w + i) * 3, color, cov * alpha);
        }
    }
}

void fill_circle(Canvas* c, double x, double y, double radius, Rgb color, double alpha) { ring(c, x, y, 0, radius, color, alpha); }

void stroke_circle(Canvas* c, double x, double y, double radius, double width, Rgb color, double alpha) {
    ring(c, x, y, fmax(radius - width / 2, 0.01), radius + width / 2, color, alpha);
}

// ---------------------------------------------------------------------------
// Lines
// ---------------------------------------------------------------------------

typedef struct { int x0, y0, x1, y1; } Dirty;

// Raises the mask to a segment's coverage. Taking the larger at each pixel joins segments without
// showing the overlap. Ends are round, which also makes the joins, unless caps says they're square.
enum { SQUARE_START = 1, SQUARE_END = 2 };

static void mask_segment(Canvas* c, Pt a, Pt b, double width, int caps, Dirty* dirty) {
    double r = fmax(width, 1.0) / 2, strength = fmin(width, 1.0);   // Hairlines fade rather than vanish.
    double reach = r + 1;
    // Cut long lines to the area on show, as zooming in can send points far outside it.
    double lo[2] = {c->clip.x0 - reach, c->clip.y0 - reach}, hi[2] = {c->clip.x1 + reach, c->clip.y1 + reach};
    double p[2] = {a.x, a.y}, v[2] = {b.x - a.x, b.y - a.y}, t0 = 0, t1 = 1;
    for (int i = 0; i < 2; i++) {
        if (v[i] == 0) {
            if (p[i] < lo[i] || p[i] > hi[i]) return;
            continue;
        }
        double ta = (lo[i] - p[i]) / v[i], tb = (hi[i] - p[i]) / v[i];
        if (ta > tb) { double t = ta; ta = tb; tb = t; }
        t0 = fmax(t0, ta); t1 = fmin(t1, tb);
    }
    if (t0 > t1) return;
    b = (Pt){a.x + v[0] * t1, a.y + v[1] * t1};
    a = (Pt){a.x + v[0] * t0, a.y + v[1] * t0};

    double dx = b.x - a.x, dy = b.y - a.y, len = hypot(dx, dy);
    if (len < 1e-9 && caps) return;
    double ux = len > 1e-9 ? dx / len : 1, uy = len > 1e-9 ? dy / len : 0;
    int y0 = (int)clampd(floor(fmin(a.y, b.y) - reach), c->clip.y0, c->clip.y1);
    int y1 = (int)clampd(ceil(fmax(a.y, b.y) + reach), c->clip.y0, c->clip.y1);
    double minx = fmin(a.x, b.x) - reach, maxx = fmax(a.x, b.x) + reach;
    for (int y = y0; y < y1; y++) {
        double left = minx, right = maxx, cy = y + 0.5;
        if (fabs(uy) > 0.05) {
            // Only the part of the row near the line.
            double mid = a.x + (cy - a.y) * ux / uy, half = (reach + 0.5) / fabs(uy) + 0.5;
            left = fmax(left, mid - half); right = fmin(right, mid + half);
        }
        int x0 = (int)clampd(floor(left), c->clip.x0, c->clip.x1), x1 = (int)clampd(ceil(right), c->clip.x0, c->clip.x1);
        if (x1 <= x0) continue;
        unsigned char* row = c->mask + (size_t)y * c->w;
        for (int x = x0; x < x1; x++) {
            double px = x + 0.5 - a.x, py = cy - a.y;
            double along = px * ux + py * uy, across = fabs(px * uy - py * ux), cov;
            if (caps & (along < len / 2 ? SQUARE_START : SQUARE_END)) {
                cov = clampd(r + 0.5 - across, 0, 1) * clampd(fmin(along, len - along) + 0.5, 0, 1);
            } else {
                double over = along < 0 ? -along : along > len ? along - len : 0;
                cov = clampd(r + 0.5 - (over > 0 ? hypot(over, across) : across), 0, 1);
            }
            unsigned char v8 = (unsigned char)(cov * strength * 255 + 0.5);
            if (v8 > row[x]) row[x] = v8;
        }
        if (x0 < dirty->x0) dirty->x0 = x0;
        if (x1 > dirty->x1) dirty->x1 = x1;
        if (y < dirty->y0) dirty->y0 = y;
        if (y + 1 > dirty->y1) dirty->y1 = y + 1;
    }
}

static void paint_mask(Canvas* c, const Dirty* d, Rgb color, double alpha) {
    for (int y = d->y0; y < d->y1; y++) {
        unsigned char* m = c->mask + (size_t)y * c->w;
        unsigned char* p = c->rgb + (size_t)y * c->w * 3;
        for (int x = d->x0; x < d->x1; x++) {
            if (m[x]) { blend(p + x * 3, color, m[x] / 255.0 * alpha); m[x] = 0; }
        }
    }
}

static bool finite_pt(Pt p) { return isfinite(p.x) && isfinite(p.y); }

void stroke_line(Canvas* c, const Pt* pts, int n, double width, LineStyle style, double scale, Rgb color, double alpha) {
    if (style == LINE_NONE || width <= 0) return;
    static const double patterns[][4] = {{0}, {0}, {6, 4, 6, 4}, {1, 2.2, 1, 2.2}, {7, 3, 1.2, 3}};
    const double* pattern = patterns[style];
    double unit = fmax(width, scale);
    Dirty dirty = {c->w, c->h, 0, 0};
    int part = 0;
    double left = pattern[0] * unit;   // How far the current dash or gap has to go.
    bool alone = true;
    for (int i = 0; i < n; i++) {
        if (!finite_pt(pts[i])) { part = 0; left = pattern[0] * unit; alone = true; continue; }
        if (i + 1 >= n || !finite_pt(pts[i + 1])) {
            if (alone) mask_segment(c, pts[i], pts[i], width, 0, &dirty);   // A point by itself still shows.
            alone = true;
            continue;
        }
        alone = false;
        Pt a = pts[i], b = pts[i + 1];
        if (style == LINE_SOLID) { mask_segment(c, a, b, width, 0, &dirty); continue; }
        double len = hypot(b.x - a.x, b.y - a.y), at = 0;
        // Dashes a long way off the plot aren't worth stepping through.
        if (len > 50.0 * (c->w + c->h)) { mask_segment(c, a, b, width, 0, &dirty); continue; }
        while (at < len) {
            bool starts = left >= pattern[part] * unit - 1e-9, ends = left <= len - at + 1e-9;
            double step = fmin(left, len - at);
            if (part % 2 == 0) {
                double t0 = at / len, t1 = (at + step) / len;
                mask_segment(c, (Pt){a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0},
                             (Pt){a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1}, width, (starts ? SQUARE_START : 0) | (ends ? SQUARE_END : 0), &dirty);
            }
            at += step;
            left -= step;
            if (left <= 1e-9) { part = (part + 1) % 4; left = pattern[part] * unit; }
        }
    }
    paint_mask(c, &dirty, color, alpha);
}

void stroke_segments(Canvas* c, const Pt* pts, int segments, double width, Rgb color, double alpha) {
    Dirty dirty = {c->w, c->h, 0, 0};
    for (int i = 0; i < segments; i++) {
        if (finite_pt(pts[2 * i]) && finite_pt(pts[2 * i + 1])) mask_segment(c, pts[2 * i], pts[2 * i + 1], width, 0, &dirty);
    }
    paint_mask(c, &dirty, color, alpha);
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

static int next_code_point(const char** s) {
    const unsigned char* p = (const unsigned char*)*s;
    int c = *p++, extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (extra) c &= 0x3F >> extra;
    else if (c >= 0x80) c = '?';
    while (extra-- && (*p & 0xC0) == 0x80) c = (c << 6) | (*p++ & 0x3F);
    *s = (const char*)p;
    return c;
}

static int find_glyph(int code) {
    int lo = 0, hi = (int)(sizeof(plot_font_glyphs) / sizeof(plot_font_glyphs[0])) - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (plot_font_glyphs[mid].code == code) return mid;
        if (plot_font_glyphs[mid].code < code) lo = mid + 1; else hi = mid - 1;
    }
    return code == '?' ? 0 : find_glyph('?');
}

// Swaps a superscript for the character to draw small and raised.
static bool superscript(int* code) {
    if (*code == 0x2070 || (*code >= 0x2074 && *code <= 0x2079)) *code = '0' + *code - 0x2070;
    else if (*code == 0xB9) *code = '1';
    else if (*code == 0xB2 || *code == 0xB3) *code = '0' + *code - 0xB0;
    else if (*code == 0x207B) *code = 0x2212;
    else return false;
    return true;
}

#define SUPER_SIZE 0.65
#define SUPER_RISE 0.34

double text_width(const char* text, double size) {
    double w = 0;
    while (*text) {
        int code = next_code_point(&text);
        bool raised = superscript(&code);
        w += plot_font_glyphs[find_glyph(code)].advance * (raised ? SUPER_SIZE : 1.0);
    }
    return w * size / PLOT_FONT_UPEM;
}

static int add_curve(Pt* out, int n, Pt a, Pt ctrl, Pt b, double pixels) {
    int steps = (int)clampd(ceil(sqrt(pixels) * 0.9), 2, 12);
    for (int i = 1; i <= steps; i++) {
        double t = (double)i / steps, u = 1 - t;
        out[n++] = (Pt){u * u * a.x + 2 * u * t * ctrl.x + t * t * b.x, u * u * a.y + 2 * u * t * ctrl.y + t * t * b.y};
    }
    return n;
}

static void draw_glyph(Canvas* c, int glyph, double x, double y, double scale, double ca, double sa, Rgb color) {
    enum { MAX_POINTS = 4096, MAX_CONTOURS = 32 };
    static Pt outline[MAX_POINTS];
    int counts[MAX_CONTOURS], total = 0, contours = plot_font_glyphs[glyph].contours;
    const short* d = plot_font_data + plot_font_glyphs[glyph].start;
    if (contours > MAX_CONTOURS) contours = MAX_CONTOURS;
    for (int k = 0; k < contours; k++) {
        int n = *d++;
        if (total + n * 13 + 2 > MAX_POINTS) { contours = k; break; }
#define GLYPH_X(i) (d[2 * ((i) % n)] >> 1)
#define GLYPH_Y(i) (d[2 * ((i) % n) + 1])
#define GLYPH_ON(i) (d[2 * ((i) % n)] & 1)
#define PLACE(px, py) ((Pt){x + ((px) * ca - (py) * sa) * scale, y - ((px) * sa + (py) * ca) * scale})
        int start = 0, m = total;
        while (start < n && !GLYPH_ON(start)) start++;
        Pt first = start < n ? PLACE(GLYPH_X(start), GLYPH_Y(start))
                             : PLACE((GLYPH_X(0) + GLYPH_X(1)) / 2.0, (GLYPH_Y(0) + GLYPH_Y(1)) / 2.0);
        if (start == n) start = 0;
        Pt at = first;
        outline[m++] = at;
        for (int i = 1; i <= n; i++) {
            int j = start + i;
            Pt p = PLACE(GLYPH_X(j), GLYPH_Y(j));
            if (GLYPH_ON(j)) { outline[m++] = p; at = p; continue; }
            Pt end;
            if (i == n) end = first;
            else if (GLYPH_ON(j + 1)) { end = PLACE(GLYPH_X(j + 1), GLYPH_Y(j + 1)); i++; }
            else end = PLACE((GLYPH_X(j) + GLYPH_X(j + 1)) / 2.0, (GLYPH_Y(j) + GLYPH_Y(j + 1)) / 2.0);
            m = add_curve(outline, m, at, p, end, scale * PLOT_FONT_UPEM);
            at = end;
        }
        counts[k] = m - total;
        total = m;
        d += 2 * n;
    }
    fill_path(c, outline, counts, contours, color, 1.0);
}

void draw_text(Canvas* c, double x, double y, const char* text, double size, double angle, double anchor_x,
               double anchor_y, Rgb color) {
    double ca = cos(angle * PI / 180), sa = sin(angle * PI / 180), scale = size / PLOT_FONT_UPEM;
    // The box runs from the top of the capitals to the baseline.
    double cap = 0.711 * size, dx = -anchor_x * text_width(text, size), dy = (1 - anchor_y) * cap;
    x += dx * ca + dy * sa;
    y += -dx * sa + dy * ca;
    while (*text) {
        int code = next_code_point(&text);
        bool raised = superscript(&code);
        int glyph = find_glyph(code);
        double s = raised ? scale * SUPER_SIZE : scale, rise = raised ? SUPER_RISE * size : 0;
        draw_glyph(c, glyph, x - rise * sa, y - rise * ca, s, ca, sa, color);
        x += plot_font_glyphs[glyph].advance * s * ca;
        y -= plot_font_glyphs[glyph].advance * s * sa;
    }
}

// ---------------------------------------------------------------------------
// PNG
// ---------------------------------------------------------------------------

typedef struct { unsigned char* data; size_t len, cap; uint32_t bits; int nbits; bool failed; } Out;

static void put_byte(Out* o, unsigned v) {
    if (o->len == o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 1 << 16;
        unsigned char* p = realloc(o->data, cap);
        if (!p) { o->failed = true; return; }
        o->data = p;
        o->cap = cap;
    }
    o->data[o->len++] = (unsigned char)v;
}

static void put_u32(Out* o, uint32_t v) { for (int s = 24; s >= 0; s -= 8) put_byte(o, v >> s & 255); }

static void put_bits(Out* o, uint32_t v, int n) {
    o->bits |= v << o->nbits;
    o->nbits += n;
    while (o->nbits >= 8) { put_byte(o, o->bits & 255); o->bits >>= 8; o->nbits -= 8; }
}

static void put_code(Out* o, int symbol) {   // The fixed Huffman code for a literal or length.
    int code, n;
    if (symbol < 144) { code = 0x30 + symbol; n = 8; }
    else if (symbol < 256) { code = 0x190 + symbol - 144; n = 9; }
    else if (symbol < 280) { code = symbol - 256; n = 7; }
    else { code = 0xC0 + symbol - 280; n = 8; }
    uint32_t flipped = 0;
    for (int i = 0; i < n; i++) flipped |= (uint32_t)(code >> i & 1) << (n - 1 - i);
    put_bits(o, flipped, n);
}

static void deflate_fixed(Out* o, const unsigned char* in, size_t n) {
    static const short len_base[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
    static const char len_extra[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
    static const short dist_base[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    enum { HASH = 1 << 15 };
    size_t* head = calloc(HASH, sizeof(size_t));   // The position after each hash's last appearance.
    if (!head) { o->failed = true; return; }
    put_bits(o, 1, 1);
    put_bits(o, 1, 2);
    for (size_t i = 0; i < n;) {
        int best = 0;
        size_t dist = 0;
        if (i + 3 <= n) {
            uint32_t h = ((in[i] | in[i + 1] << 8 | (uint32_t)in[i + 2] << 16) * 2654435761u) >> 17;
            size_t prev = head[h];
            head[h] = i + 1;
            if (prev && i - (prev - 1) <= 32768) {
                size_t p = prev - 1;
                int limit = n - i < 258 ? (int)(n - i) : 258;
                while (best < limit && in[p + best] == in[i + best]) best++;
                dist = i - p;
            }
        }
        if (best < 3) { put_code(o, in[i++]); continue; }
        int k = 28;
        while (len_base[k] > best) k--;
        put_code(o, 257 + k);
        put_bits(o, (uint32_t)(best - len_base[k]), len_extra[k]);
        int d = 29;
        while (dist_base[d] > (int)dist) d--;
        uint32_t flipped = 0;
        for (int b = 0; b < 5; b++) flipped |= (uint32_t)(d >> b & 1) << (4 - b);
        put_bits(o, flipped, 5);
        put_bits(o, (uint32_t)(dist - dist_base[d]), d < 4 ? 0 : d / 2 - 1);
        i += best;
    }
    put_code(o, 256);
    if (o->nbits) put_bits(o, 0, 8 - o->nbits);
    free(head);
}

static void put_chunk(Out* o, const char* type, const unsigned char* data, size_t n) {
    static uint32_t table[256];
    if (!table[1]) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    }
    put_u32(o, (uint32_t)n);
    size_t start = o->len;
    for (int i = 0; i < 4; i++) put_byte(o, (unsigned char)type[i]);
    for (size_t i = 0; i < n; i++) put_byte(o, data[i]);
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = start; i < o->len; i++) crc = table[(crc ^ o->data[i]) & 255] ^ (crc >> 8);
    put_u32(o, ~crc);
}

bool write_png(const char* path, const unsigned char* rgb, int w, int h) {
    size_t stride = (size_t)w * 3 + 1, n = stride * h;
    unsigned char* raw = malloc(n);
    Out body = {0}, file = {0};
    bool ok = raw != NULL;
    if (ok) {
        uint32_t a = 1, b = 0;
        for (int y = 0; y < h; y++) {
            unsigned char* row = raw + stride * y;
            const unsigned char *src = rgb + (size_t)y * w * 3, *up = src - (size_t)w * 3;
            row[0] = y ? 2 : 0;   // Each row as its difference from the one above, which suits plots.
            for (int x = 0; x < w * 3; x++) row[x + 1] = (unsigned char)(y ? src[x] - up[x] : src[x]);
        }
        for (size_t i = 0; i < n; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
        put_byte(&body, 0x78);
        put_byte(&body, 0x01);
        deflate_fixed(&body, raw, n);
        put_u32(&body, b << 16 | a);

        static const unsigned char magic[] = {0x89, 'P', 'N', 'G', 13, 10, 26, 10};
        for (int i = 0; i < 8; i++) put_byte(&file, magic[i]);
        unsigned char head[13] = {(unsigned char)(w >> 24), (unsigned char)(w >> 16), (unsigned char)(w >> 8), (unsigned char)w,
                                  (unsigned char)(h >> 24), (unsigned char)(h >> 16), (unsigned char)(h >> 8), (unsigned char)h, 8, 2, 0, 0, 0};
        put_chunk(&file, "IHDR", head, 13);
        put_chunk(&file, "IDAT", body.data, body.len);
        put_chunk(&file, "IEND", NULL, 0);
        ok = !body.failed && !file.failed;
        FILE* f = ok ? fopen(path, "wb") : NULL;
        ok = f && fwrite(file.data, 1, file.len, f) == file.len;
        if (f && fclose(f) != 0) ok = false;
    }
    free(raw);
    free(body.data);
    free(file.data);
    return ok;
}
