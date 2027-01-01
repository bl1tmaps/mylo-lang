// Tests the plotting core: axis steps above all, then data checks, drawing and the mouse.

#include "plot_figure.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, failures;
static void check(bool ok, const char* file, int line, const char* what) {
    checks++;
    if (ok) return;
    failures++;
    printf("%s:%d: FAILED: %s\n", file, line, what);
}
#define CHECK(x) check(x, __FILE__, __LINE__, #x)

static void check_text(const char* got, const char* want, int line) {
    checks++;
    if (strcmp(got, want) == 0) return;
    failures++;
    printf("%s:%d: FAILED: expected '%s' but got '%s'\n", __FILE__, line, want, got);
}
#define CHECK_TEXT(got, want) check_text(got, want, __LINE__)

// Lays out an axis and joins its labels: "0 1 2".
static const char* labels(Axis* a, double length, bool along) {
    static char out[4096];
    axis_layout(a, length, 12, along);
    out[0] = '\0';
    for (int i = 0; i < a->ticks.n; i++) {
        if (i) strcat(out, " ");
        strcat(out, a->ticks.label[i][0] ? a->ticks.label[i] : "_");
    }
    return out;
}

static Axis axis_of(double lo, double hi) {
    Axis a = {0};
    a.data_lo = lo;
    a.data_hi = hi;
    a.set_minor = -1;
    return a;
}

static const char* auto_labels(double lo, double hi) {
    Axis a = axis_of(lo, hi);
    return labels(&a, 560, true);
}

static void test_automatic_steps(void) {
    CHECK_TEXT(auto_labels(0, 10), "0 1 2 3 4 5 6 7 8 9 10");
    CHECK_TEXT(auto_labels(0, 1), "0 0.1 0.2 0.3 0.4 0.5 0.6 0.7 0.8 0.9 1");
    CHECK_TEXT(auto_labels(-1, 1), "-1 -0.8 -0.6 -0.4 -0.2 0 0.2 0.4 0.6 0.8 1");
    CHECK_TEXT(auto_labels(0, 30), "0 5 10 15 20 25 30");
    CHECK_TEXT(auto_labels(3, 97), "0 10 20 30 40 50 60 70 80 90 100");
    CHECK_TEXT(auto_labels(-37, 122), "-40 -20 0 20 40 60 80 100 120 140");
    CHECK_TEXT(auto_labels(0, 12345), "0 2000 4000 6000 8000 10000 12000 14000");
    CHECK_TEXT(auto_labels(1990, 2026), "1990 1995 2000 2005 2010 2015 2020 2025 2030");
    // One value, or none, still gets a sensible axis.
    CHECK_TEXT(auto_labels(0, 0), "-1 -0.8 -0.6 -0.4 -0.2 0 0.2 0.4 0.6 0.8 1");
    CHECK_TEXT(auto_labels(5, 5), "4 4.2 4.4 4.6 4.8 5 5.2 5.4 5.6 5.8 6");
    CHECK_TEXT(auto_labels(INFINITY, -INFINITY), "0 0.1 0.2 0.3 0.4 0.5 0.6 0.7 0.8 0.9 1");

    // Less room means fewer steps.
    Axis a = axis_of(0, 10);
    CHECK_TEXT(labels(&a, 150, true), "0 2 4 6 8 10");
    a = axis_of(0, 10);
    CHECK_TEXT(labels(&a, 60, false), "0 5 10");
    a = axis_of(0, 1);
    CHECK_TEXT(labels(&a, 120, false), "0 0.25 0.5 0.75 1");

    // Shared factors and offsets.
    a = axis_of(0, 2.5e6);
    CHECK_TEXT(labels(&a, 560, true), "0 0.5 1 1.5 2 2.5");
    CHECK_TEXT(a.ticks.note, "×10⁶");
    a = axis_of(1e-6, 9e-6);
    CHECK_TEXT(labels(&a, 560, true), "1 2 3 4 5 6 7 8 9");
    CHECK_TEXT(a.ticks.note, "×10⁻⁶");
    a = axis_of(1000000, 1000000.5);
    labels(&a, 560, true);
    CHECK_TEXT(a.ticks.note, "+1,000,000");

    // Counts and cells never get half steps.
    a = axis_of(0.5, 3.5);
    a.mode = LIMITS_TIGHT;
    a.whole = true;
    CHECK_TEXT(labels(&a, 560, true), "1 2 3");
}

// The rules every automatic axis has to keep, over ranges of every size.
static void test_step_rules(void) {
    srand(1);
    int bad = 0;
    for (int i = 0; i < 60000 && bad < 5; i++) {
        double size = pow(10, rand() % 24 - 12) * (1 + rand() % 1000 / 100.0), middle = size * (rand() % 2001 - 1000) / 250.0;
        Axis a = axis_of(middle - size / 2, middle + size / 2);
        double length = 40 + rand() % 1200;
        bool along = rand() % 2;
        axis_layout(&a, length, 12, along);
        const Ticks* t = &a.ticks;
        const char* wrong = NULL;
        double digits = t->step / pow(10, floor(log10(t->step) + 1e-9));
        if (fabs(digits - 1) > 1e-6 && fabs(digits - 2) > 1e-6 && fabs(digits - 2.5) > 1e-6 && fabs(digits - 5) > 1e-6) wrong = "the step isn't 1, 2, 2.5 or 5";
        if (t->n < 2) wrong = "fewer than two ticks";
        if (t->n > 11) wrong = "more than ten steps";
        if (a.lo > a.data_lo + size * 1e-5 || a.hi < a.data_hi - size * 1e-5) wrong = "the limits cut off data";
        if (t->at[0] > a.lo + t->step * 1e-5 || t->at[t->n - 1] < a.hi - t->step * 1e-5) wrong = "the limits aren't on ticks";
        if (a.data_lo - a.lo > t->step * 1.0001 || a.hi - a.data_hi > t->step * 1.0001) wrong = "more than a step of empty space";
        for (int k = 0; k < t->n && !wrong; k++) {
            if (fabs(t->at[k] / t->step - round(t->at[k] / t->step)) > 1e-5) wrong = "a tick isn't a multiple of the step";
            if (strchr(t->label[k], 'e')) wrong = "a label has an exponent";
            if (strcmp(t->label[k], "-0") == 0) wrong = "minus zero";
            if (!k) continue;
            if (strcmp(t->label[k], t->label[k - 1]) == 0) wrong = "two ticks share a label";
            double room = length / (a.hi - a.lo) * (t->at[k] - t->at[k - 1]);
            double need = along ? (text_width(t->label[k], 12) + text_width(t->label[k - 1], 12)) / 2 : 12;
            if (room < need && t->n > 2) wrong = "labels overlap";
        }
        checks++;
        if (wrong) {
            bad++;
            failures++;
            printf("FAILED: %s: %.17g to %.17g over %g pixels %s, step %g, first labels '%s' '%s'\n", wrong, a.data_lo, a.data_hi, length,
                   along ? "across" : "up", t->step, t->label[0], t->n > 1 ? t->label[1] : "");
        }
    }
}

static void test_setting_steps(void) {
    Axis a = axis_of(0, 24);
    a.set_step = 6;
    CHECK_TEXT(labels(&a, 560, true), "0 6 12 18 24");
    a = axis_of(1, 9);
    a.set_step = 2.5;
    CHECK_TEXT(labels(&a, 560, true), "0 2.5 5 7.5 10");
    // A step that leaves no room keeps its ticks but thins the labels.
    a = axis_of(0, 40);
    a.set_step = 1;
    const char* text = labels(&a, 400, true);
    CHECK(a.ticks.n == 41);
    CHECK(strncmp(text, "0 _ 2 _ 4", 9) == 0 || strncmp(text, "0 _ _ _ _ 5", 11) == 0);
    // And a mistaken one can't draw a million ticks.
    a = axis_of(0, 1000);
    a.set_step = 1e-6;
    labels(&a, 400, true);
    CHECK(a.ticks.n >= 2 && a.ticks.n <= MAX_TICKS);

    double at[] = {0, 1, 5, 20};
    a = axis_of(2, 12);
    a.set_ticks = at;
    a.set_ticks_n = 4;
    CHECK_TEXT(labels(&a, 560, true), "0 1 5 20");
    CHECK(a.lo == 0 && a.hi == 20);
    char* names[] = {"none", "low", "mid", "high"};
    a.set_labels = names;
    a.set_labels_n = 4;
    CHECK_TEXT(labels(&a, 560, true), "none low mid high");
    // Labels stay with their own ticks when the limits leave some out.
    a.fixed_lo = a.fixed_hi = true;
    a.set_lo = 1;
    a.set_hi = 6;
    CHECK_TEXT(labels(&a, 560, true), "low mid");

    a = axis_of(0, 10);
    a.set_count = 4;
    CHECK_TEXT(labels(&a, 560, true), "0 2.5 5 7.5 10");
    a = axis_of(0.3, 9.7);
    a.fixed_lo = a.fixed_hi = true;
    a.set_lo = 0.3;
    a.set_hi = 9.7;
    CHECK_TEXT(labels(&a, 560, true), "1 2 3 4 5 6 7 8 9");
    CHECK(a.lo == 0.3 && a.hi == 9.7);
    a = axis_of(0, 10);
    a.set_step = 5;
    a.set_minor = 5;
    labels(&a, 560, true);
    CHECK(a.ticks.minor_n == 8 && a.ticks.minor[0] == 1 && a.ticks.minor[4] == 6);
}

static void test_log_axis(void) {
    Axis a = axis_of(3, 40000);
    a.log = true;
    CHECK_TEXT(labels(&a, 560, true), "10⁰ 10¹ 10² 10³ 10⁴ 10⁵");
    CHECK(a.lo == 1 && a.hi == 100000);
    CHECK(a.ticks.minor_n == 40);
    CHECK(fabs(axis_place(&a, 1000) - 0.6) < 1e-12);
    CHECK(fabs(axis_value(&a, 0.6) - 1000) < 1e-9);
    a = axis_of(1e-8, 1e12);
    a.log = true;
    labels(&a, 300, true);
    CHECK(a.ticks.n >= 3 && a.ticks.n <= 12);
    a = axis_of(-5, 100);   // Values that can't be shown don't break it.
    a.log = true;
    labels(&a, 300, true);
    CHECK(a.lo > 0 && a.hi >= 100 && a.ticks.n >= 2);
}

static void test_formats(void) {
    char out[64];
    static const struct { const char* format; double v; const char* want; } cases[] = {
        {"comma", 1234567, "1,234,567"}, {"comma", -1234.5, "-1,234.5"}, {"comma", 999, "999"}, {"comma", -100, "-100"},
        {"percent", 0.25, "25%"}, {"si", 1500, "1.5k"}, {"si", 2e6, "2M"}, {"si", 0, "0"}, {"si", 0.005, "5m"}, {"sci", 12000, "1.2e4"},
        {"%.2f", 3.14159, "3.14"}, {"$%d", 42, "$42"}, {"%d%%", 7, "7%"}, {"%.1f", -0.01, "0.0"}, {"%g km", 5, "5 km"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CHECK(format_valid(cases[i].format));
        format_value(out, sizeof(out), cases[i].format, cases[i].v);
        CHECK_TEXT(out, cases[i].want);
    }
    static const char* bad[] = {"%s", "%n", "%d %d", "none", "%", "%*d", "%999f", "%.999f", "%ld"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) CHECK(!format_valid(bad[i]));
}

// ---------------------------------------------------------------------------
// Figures
// ---------------------------------------------------------------------------

// Mylo arrays have a type and a length in front of their values. These last until the next 64.
static void* array_of(int type, const double* v, int n) {
    static double* kept[64];
    static int next;
    double* a = calloc(n + 3, sizeof(double));
    free(kept[next]);
    kept[next] = a;
    next = (next + 1) % 64;
    a[0] = type;
    a[1] = n;
    for (int i = 0; i < n; i++) {
        if (type == -30) ((uint8_t*)(a + 2))[i] = (uint8_t)v[i];
        else if (type == -11) ((int32_t*)(a + 2))[i] = (int32_t)v[i];
        else if (type == -14) ((float*)(a + 2))[i] = (float)v[i];
        else a[i + 2] = v[i];
    }
    return a + 2;
}
#define LIST(...) array_of(-35, (double[]){__VA_ARGS__}, (int)(sizeof((double[]){__VA_ARGS__}) / sizeof(double)))
#define NONE array_of(-1, NULL, 0)

static int add(int f, const char* kind, void* a, void* b, void* c, void* d, const char* format) { return (int)mplot_add(f, kind, a, b, c, d, format); }

static void test_data(void) {
    int f = (int)mplot_new(400, 300);
    int n;
    static const int types[] = {-1, -35, -30, -11, -14};
    for (int i = 0; i < 5; i++) {
        double* v = read_array(array_of(types[i], (double[]){1, 2, 250}, 3), &n);
        CHECK(n == 3 && v[0] == 1 && v[2] == 250);
        free(v);
    }
    CHECK(read_array(NULL, &n) == NULL && n == 0);

    CHECK(add(f, "hist", LIST(1, 1, 2, 2, 2, 3), NONE, LIST(0.5, 1.5, 2.5, 3.5), NONE, ""));
    const Artist* a = find_figure(f)->last;
    CHECK(a->nx == 3 && a->y[0] == 2 && a->y[1] == 3 && a->y[2] == 1);
    double many[1000], total = 0;
    for (int i = 0; i < 1000; i++) many[i] = sin(i * 12.9898) * 50;
    CHECK(add(f, "hist", array_of(-35, many, 1000), NONE, NONE, NONE, ""));
    a = find_figure(f)->last;
    for (int i = 0; i < a->nx; i++) total += a->y[i];
    CHECK(total == 1000 && a->nx >= 5 && a->nx <= 40);

    double sorted[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 30};
    BoxStats s = box_stats(sorted, 10);
    CHECK(s.median == 5.5 && s.q1 == 3 && s.q3 == 8 && s.low == 1 && s.high == 9);

    mplot_set(f, "clear", NONE);
    CHECK(add(f, "stacked", NONE, LIST(1, 2, 3, -4, 5, 6), LIST(3), NONE, ""));
    const Axes* ax = find_figure(f)->current;
    CHECK(ax->count == 3 && ax->artists[2]->z[0] == 3 && ax->artists[2]->y[0] == 6);
    CHECK(ax->artists[1]->z[1] == 0 && ax->artists[2]->y[1] == 11);   // The -4 hangs below.

    // A sphere's surface has the right area.
    enum { N = 21 };
    static double v[N * N * N];
    for (int i = 0; i < N * N * N; i++) v[i] = -hypot(hypot(i % N - 10, i / N % N - 10), i / N / N - 10);
    mplot_set(f, "clear", NONE);
    CHECK(add(f, "isosurface", array_of(-35, v, N * N * N), LIST(N, N, N), LIST(-7), NONE, ""));
    a = find_figure(f)->last;
    double area = 0;
    for (int i = 0; i < a->nx; i += 3) {
        const double* p = a->x + 3 * i;
        double u[3], w[3];
        for (int k = 0; k < 3; k++) { u[k] = p[3 + k] - p[k]; w[k] = p[6 + k] - p[k]; }
        area += sqrt(pow(u[1] * w[2] - u[2] * w[1], 2) + pow(u[2] * w[0] - u[0] * w[2], 2) + pow(u[0] * w[1] - u[1] * w[0], 2)) / 2;
    }
    CHECK(fabs(area - 4 * PI * 49) < 4 * PI * 49 * 0.02);
    mplot_close(f);
}

// Mistakes are refused with a reason, and never crash.
static void test_mistakes(void) {
    int f = (int)mplot_new(400, 300);
    CHECK(!add(f, "plot", LIST(1, 2), LIST(1, 2, 3), NONE, NONE, ""));
    CHECK_TEXT(mplot_error(), "plot: x has 2 values but y has 3");
    CHECK(!add(f, "plot", NONE, NONE, NONE, NONE, ""));
    CHECK(!add(f, "plot", LIST(1), LIST(1), NONE, NONE, "q!"));
    CHECK(!add(f, "nonsense", LIST(1), LIST(1), NONE, NONE, ""));
    CHECK(!add(f, "errorbar", LIST(1, 2), LIST(1, 2), LIST(1, 2, 3), NONE, ""));
    CHECK(!add(f, "surf", LIST(1, 2), LIST(1, 2), LIST(1, 2, 3), NONE, ""));
    CHECK(!add(f, "imagesc", LIST(1, 2, 3), LIST(2, 2), NONE, NONE, ""));
    CHECK(!add(f, "volshow", LIST(1, 2, 3), LIST(2, 2, 2), NONE, NONE, ""));
    CHECK(!add(f, "pie", LIST(1, -1), NONE, NONE, NONE, ""));
    CHECK(!add(f, "isosurface", LIST(1, 1, 1, 1, 1, 1, 1, 1), LIST(2, 2, 2), LIST(5), NONE, ""));
    CHECK(!add(f, "plot", NULL, NULL, NULL, NULL, NULL));
    CHECK(!add(999, "plot", LIST(1), LIST(1), NONE, NONE, ""));
    CHECK(!mplot_set(f, "xstep", LIST(-1)));
    CHECK(!mplot_set(f, "xticks", LIST(3, 2, 1)));
    CHECK(!mplot_set(f, "xlim", LIST(2, 2)));
    CHECK(!mplot_set(f, "nothing", LIST(1)));
    CHECK(!mplot_set(f, "item.width", LIST(1)));
    CHECK(!mplot_set(f, "subplot", LIST(2, 2, 5)));
    CHECK(!mplot_set_text(f, "colormap", "mud"));
    CHECK(!mplot_set_text(f, "xformat", "%s"));
    CHECK(!mplot_new(0, 100));
    CHECK(!mplot_save(f, "plot.jpg"));
    CHECK(!mplot_render(f, array_of(-30, (double[]){0, 0, 0}, 3), 100, 100));
    CHECK(!mplot_render(f, array_of(-11, (double[]){0, 0, 0}, 3), 1, 1));   // Neither bytes nor a list.
    // 2D and 3D don't mix in one set of axes.
    CHECK(add(f, "plot", LIST(1, 2), LIST(1, 2), NONE, NONE, ""));
    CHECK(!add(f, "plot3", LIST(1, 2), LIST(1, 2), LIST(1, 2), NONE, ""));
    mplot_close(f);
    CHECK(!mplot_close(f));
    CHECK(!mplot_set(f, "grid", LIST(1)));
}

// How many pixels differ from the corner, or -1 if anything was written outside the picture.
static int drawn(int f, int w, int h) {
    size_t n = (size_t)w * h * 3;
    unsigned char* rgb = malloc(n + 64);
    memset(rgb, 0xAB, n + 64);
    Figure* fig = find_figure(f);
    int ink = draw_figure(fig, rgb, w, h) ? 0 : -1;
    for (int i = 0; i < 64; i++) if (rgb[n + i] != 0xAB) ink = -1;
    for (size_t i = 0; ink >= 0 && i < n; i += 3) ink += memcmp(rgb + i, rgb, 3) != 0;
    free(rgb);
    return ink;
}

static void test_drawing(void) {
    double grid[20], volume[27], picture[36], x[] = {1, 2, 3, 4, 5}, y[] = {3, 1, NAN, 5, 2}, z[] = {1, 2, 3, 4, 5};
    for (int i = 0; i < 20; i++) grid[i] = sin(i);
    for (int i = 0; i < 27; i++) volume[i] = sin(i);
    for (int i = 0; i < 36; i++) picture[i] = i * 7;
#define X array_of(-35, x, 5)
#define Y array_of(-35, y, 5)
#define Z array_of(-35, z, 5)
#define GRID array_of(-35, grid, 20)
#define VOLUME array_of(-35, volume, 27)
    static const char* kinds[] = {"plot", "scatter", "bar", "barh", "stacked", "stackedh", "hist", "boxplot", "stem", "stairs", "area", "fill", "errorbar",
        "pie", "imshow", "imagesc", "contour", "contourf", "quiver", "text", "hline", "vline", "plot3", "scatter3", "surf", "mesh", "surface", "contour3",
        "bar3", "volshow", "isosurface", "slicex", "slicey", "slicez", "text3"};
    for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
        const char* k = kinds[i];
        int f = (int)mplot_new(320, 240), empty = drawn(f, 320, 240), ok;
        bool three = strstr(k, "3") || !strcmp(k, "surf") || !strcmp(k, "mesh") || !strcmp(k, "surface");
        if (!strcmp(k, "hist") || !strcmp(k, "boxplot")) ok = add(f, k, Z, NONE, NONE, NONE, "");
        else if (!strcmp(k, "pie")) ok = add(f, k, Z, NONE, NONE, NONE, "");
        else if (!strcmp(k, "imshow")) ok = add(f, k, array_of(-30, picture, 36), LIST(3, 4), NONE, NONE, "");
        else if (!strcmp(k, "imagesc") || !strcmp(k, "bar3")) ok = add(f, k, GRID, LIST(4, 5), NONE, NONE, "");
        else if (!strncmp(k, "contour", 7) || !strcmp(k, "surf") || !strcmp(k, "mesh")) ok = add(f, k, X, LIST(1, 2, 3, 4), GRID, NONE, "");
        else if (!strcmp(k, "surface")) ok = add(f, k, LIST(0, 1, 0, 1), LIST(0, 0, 1, 1), LIST(0, 1, 2, 1), LIST(2, 2), "");
        else if (!strcmp(k, "text")) ok = add(f, k, LIST(0.5, 0.5), NONE, NONE, NONE, "hi");
        else if (!strcmp(k, "text3")) ok = add(f, k, LIST(0.5, 0.5, 0.5), NONE, NONE, NONE, "hi");
        else if (strstr(k, "line")) ok = add(f, k, LIST(2), NONE, NONE, NONE, "");
        else if (!strcmp(k, "volshow")) ok = add(f, k, VOLUME, LIST(3, 3, 3), NONE, NONE, "");
        else if (!strcmp(k, "isosurface")) ok = add(f, k, VOLUME, LIST(3, 3, 3), LIST(0), NONE, "");
        else if (!strncmp(k, "slice", 5)) ok = add(f, k, VOLUME, LIST(3, 3, 3), LIST(1.5, 3), NONE, "");
        else if (!strcmp(k, "fill")) ok = add(f, k, X, Z, NONE, NONE, "");
        else if (!strcmp(k, "errorbar")) ok = add(f, k, X, Y, LIST(1), NONE, "");
        else ok = add(f, k, X, Y, !strcmp(k, "quiver") || three ? Z : NONE, !strcmp(k, "quiver") ? Z : NONE, "");
        if (!ok) printf("%s was refused: %s\n", k, mplot_error());
        CHECK(ok);
        mplot_set(f, "colorbar", LIST(1));
        mplot_set_text(f, "item.label", "name");
        int ink = drawn(f, 320, 240);
        if (ink <= 0 || ink == empty) printf("%s drew %d\n", k, ink);
        CHECK(ink > 0 && ink != empty);
        // Any size, angle, zoom or transparency has to draw without going outside the picture.
        static const int sizes[][2] = {{1, 1}, {7, 300}, {300, 5}, {61, 47}, {500, 333}};
        for (int s = 0; s < 5; s++) CHECK(drawn(f, sizes[s][0], sizes[s][1]) >= 0);
        mplot_set(f, "item.alpha", LIST(0.5));
        mplot_set(f, "item.lit", LIST(1));
        mplot_set(f, "dark", LIST(1));
        static const double views[][3] = {{0, 90, 1}, {0, 0, 1}, {90, -90, 3}, {200, -20, 15}, {45, 45, 0.3}};
        for (int s = 0; s < 5; s++) {
            mplot_set(f, "view", LIST(views[s][0], views[s][1]));
            CHECK(mplot_set(f, "zoom", LIST(views[s][2])));
            CHECK(drawn(f, 200, 150) > 0);
        }
        mplot_set(f, "xlim", LIST(1.7, 2.2));
        mplot_set(f, "ylim", LIST(2, 2.4));
        CHECK(drawn(f, 200, 150) >= 0);
        for (int d = 0; d < 3; d++) {
            mplot_set(f, (const char*[]){"xlim", "ylim", "zlim"}[d], NONE);
            mplot_set(f, (const char*[]){"xlog", "ylog", "zlog"}[d], LIST(1));
            mplot_set(f, (const char*[]){"xreverse", "yreverse", "zreverse"}[d], LIST(1));
        }
        CHECK(drawn(f, 200, 150) >= 0);
        mplot_close(f);
    }
    // Values that aren't there, or are as big as they get.
    int f = (int)mplot_new(320, 240);
    CHECK(add(f, "plot", LIST(1, 2, 3), LIST(NAN, INFINITY, -INFINITY), NONE, NONE, "-o"));
    CHECK(add(f, "plot", LIST(1, 2, 3), LIST(-1e308, 1e308, 0), NONE, NONE, "--s"));
    CHECK(drawn(f, 320, 240) > 0);
    mplot_close(f);
}

static void test_layout(void) {
    int f = (int)mplot_new(800, 600);
    double v[4] = {0}, w[4];
    // Plots in a row share an edge, whatever their labels are.
    for (int i = 1; i <= 4; i++) {
        mplot_set(f, "subplot", LIST(2, 2, i));
        double top = i % 2 ? 1 : 123456;
        CHECK(add(f, "plot", LIST(0, 1), LIST(0, top), NONE, NONE, ""));
        if (i == 1) mplot_set_text(f, "xlabel", "label");
    }
    Figure* fig = find_figure(f);
    layout_figure(fig);
    CHECK(fig->axes[0]->y1 == fig->axes[1]->y1 && fig->axes[0]->x0 == fig->axes[2]->x0 && fig->axes[1]->x1 == fig->axes[3]->x1);
    CHECK(fig->axes[0]->x1 < fig->axes[1]->x0 && fig->axes[0]->y1 < fig->axes[2]->y0);
    mplot_set(f, "clear", NONE);
    // Bars stand on zero, and lines don't have to.
    CHECK(add(f, "bar", NONE, LIST(95, 97, 99), NONE, NONE, ""));
    void* out = array_of(-35, v, 4);
    CHECK(mplot_get(f, "ylim", out) == 2);
    memcpy(w, out, sizeof(w));
    CHECK(w[0] == 0 && w[1] == 100);
    mplot_close(f);
}

static void test_mouse(void) {
    int f = (int)mplot_new(400, 300);
    CHECK(add(f, "plot", LIST(0, 10), LIST(0, 10), NONE, NONE, ""));
    CHECK(drawn(f, 400, 300) > 0);
    Figure* fig = find_figure(f);
    fig->drawn_w = 400;
    fig->drawn_h = 300;
    Axes* ax = fig->current;
    double cx = (ax->x0 + ax->x1) / 800, cy = (ax->y0 + ax->y1) / 600, tenth = (ax->x1 - ax->x0) / 4000;
    const double rest[] = {cx, cy, 0, 0, 0, 0}, press[] = {cx, cy, 1, 0, 0, 0}, drag[] = {cx + tenth, cy, 1, 0, 0, 0};
    const double wheel[] = {cx, cy, 0, 0, 1, 0}, home[] = {cx, cy, 0, 0, 0, MPLOT_KEY_HOME}, grid_key[] = {cx, cy, 0, 0, 0, MPLOT_KEY_GRID};
    CHECK(!interact(fig, rest, 6) && !interact(fig, press, 6));
    CHECK(interact(fig, drag, 6));
    CHECK(fabs(ax->axis[0].lo + 1) < 0.01 && fabs(ax->axis[0].hi - 9) < 0.01 && ax->axis[1].lo == 0);   // The data follows the mouse.
    interact(fig, rest, 6);
    CHECK(interact(fig, home, 6));
    layout_figure(fig);
    CHECK(ax->axis[0].lo == 0 && ax->axis[0].hi == 10);
    CHECK(interact(fig, wheel, 6));
    CHECK(fabs(ax->axis[0].hi - ax->axis[0].lo - 10 / 1.15) < 1e-6 && fabs(ax->axis[0].lo + ax->axis[0].hi - 10) < 0.1);
    CHECK(interact(fig, grid_key, 6) && ax->grid);
    for (int i = 0; i < 2000; i++) interact(fig, wheel, 6);   // Zooming stops before it breaks.
    CHECK(ax->axis[0].hi > ax->axis[0].lo && drawn(f, 400, 300) > 0);
    mplot_close(f);

    f = (int)mplot_new(400, 300);
    CHECK(add(f, "plot3", LIST(0, 1), LIST(0, 1), LIST(0, 1), NONE, ""));
    CHECK(drawn(f, 400, 300) > 0);
    fig = find_figure(f);
    fig->drawn_w = 400;
    fig->drawn_h = 300;
    interact(fig, press, 6);
    CHECK(interact(fig, drag, 6) && fig->current->azimuth < -37.5 && fig->dragging);
    CHECK(interact(fig, rest, 6) && !fig->dragging);   // Drawn again, at full quality.
    mplot_close(f);
}

static void test_png(void) {
    unsigned char rgb[5 * 4 * 3];
    for (int i = 0; i < 60; i++) rgb[i] = (unsigned char)(i * 37);
    const char* path = "plot_test.png";
    CHECK(write_png(path, rgb, 5, 4));
    FILE* in = fopen(path, "rb");
    unsigned char head[24] = {0};
    CHECK(in && fread(head, 1, 24, in) == 24 && memcmp(head, "\x89PNG\r\n\x1a\n", 8) == 0 && head[19] == 5 && head[23] == 4);
    if (in) fclose(in);
    remove(path);
    CHECK(!write_png("no/such/folder/x.png", rgb, 5, 4));
}

int main(void) {
    test_automatic_steps();
    test_step_rules();
    test_setting_steps();
    test_log_axis();
    test_formats();
    test_data();
    test_mistakes();
    test_drawing();
    test_layout();
    test_mouse();
    test_png();
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures != 0;
}
