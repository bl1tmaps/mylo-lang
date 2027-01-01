// The functions Mylo calls, and the properties it can set.

#include "plot_figure.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_FIGURES 64
#define MAX_PIXELS 16384

static Figure* figures[MAX_FIGURES];   // A figure's id is its place here, plus one.
static char last_error[512];

int plot_fail(const char* format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(last_error, sizeof(last_error), format, args);
    va_end(args);
    fprintf(stderr, "[Plot] %s\n", last_error);
    return 0;
}

const char* mplot_error(void) { return last_error; }

static void replace_text(char** at, const char* text) {
    free(*at);
    *at = NULL;
    if (!text || !text[0]) return;
    *at = malloc(strlen(text) + 1);
    if (*at) strcpy(*at, text);
}

static bool push_text(char*** list, int* n, const char* text) {
    char** grown = realloc(*list, (*n + 1) * sizeof(char*));
    if (!grown) return false;
    *list = grown;
    grown[*n] = malloc(strlen(text) + 1);
    if (!grown[*n]) return false;
    strcpy(grown[(*n)++], text);
    return true;
}

static void free_list(char*** list, int* n) {
    for (int i = 0; i < *n; i++) free((*list)[i]);
    free(*list);
    *list = NULL;
    *n = 0;
}

// ---------------------------------------------------------------------------
// Figures and axes
// ---------------------------------------------------------------------------

static void free_axis(Axis* a) {
    free(a->set_ticks);
    free(a->categories);
    for (int i = 0; a->category_labels && i < a->categories_n; i++) free(a->category_labels[i]);
    free(a->category_labels);
    free_list(&a->set_labels, &a->set_labels_n);
}

void free_axes(Axes* ax) {
    if (!ax) return;
    for (int i = 0; i < ax->count; i++) free_artist(ax->artists[i]);
    free(ax->artists);
    for (int i = 0; i < 3; i++) { free_axis(&ax->axis[i]); free(ax->axis_label[i]); }
    free(ax->title);
    free(ax->colorbar_label);
    free(ax);
}

static Axes* new_axes(Figure* f, int rows, int cols, int first, int last) {
    Axes* ax = calloc(1, sizeof(Axes));
    Axes** grown = realloc(f->axes, (f->count + 1) * sizeof(Axes*));
    if (!ax || !grown) { free(ax); return NULL; }
    f->axes = grown;
    f->axes[f->count++] = ax;
    ax->rows = rows;
    ax->cols = cols;
    ax->first = first;
    ax->last = last;
    ax->azimuth = -37.5;
    ax->elevation = 30;
    ax->zoom = 1;
    for (int i = 0; i < 3; i++) ax->axis[i].set_minor = -1;
    return ax;
}

Axes* current_axes(Figure* f) {
    if (!f->current) f->current = new_axes(f, 1, 1, 0, 0);
    return f->current;
}

static void clear_figure(Figure* f) {
    for (int i = 0; i < f->count; i++) free_axes(f->axes[i]);
    f->count = 0;
    f->current = NULL;
    f->last = NULL;
    f->last_count = 0;
    f->drag_axes = NULL;
}

Figure* find_figure(int id) { return id >= 1 && id <= MAX_FIGURES ? figures[id - 1] : NULL; }

static Figure* need_figure(int id) {
    Figure* f = find_figure(id);
    if (!f) plot_fail("figure %d doesn't exist, or was closed", id);
    return f;
}

intptr_t mplot_new(int width, int height) {
    if (width < 50 || height < 50 || width > MAX_PIXELS || height > MAX_PIXELS) return plot_fail("a figure can't be %d x %d; each side must be 50 to %d", width, height, MAX_PIXELS);
    for (int i = 0; i < MAX_FIGURES; i++) {
        if (figures[i]) continue;
        Figure* f = calloc(1, sizeof(Figure));
        if (!f) return plot_fail("out of memory");
        f->id = i + 1;
        f->width = width;
        f->height = height;
        f->quality = 3;
        f->font = 12;
        figures[i] = f;
        return f->id;
    }
    return plot_fail("there are already %d figures; close() some first", MAX_FIGURES);
}

intptr_t mplot_close(int fig) {
    Figure* f = find_figure(fig);
    if (!f) return 0;
    clear_figure(f);
    free(f->axes);
    free(f->name);
    free(f->title);
    free(f->picture);
    free(f);
    figures[fig - 1] = NULL;
    return 1;
}

// rows, columns, and the first and last cells, counted from 1 along each row.
static int set_subplot(Figure* f, const double* v, int n) {
    if (n < 3) return plot_fail("subplot: give rows, columns and a position");
    int rows = (int)v[0], cols = (int)v[1], first = (int)v[2] - 1, last = n > 3 ? (int)v[3] - 1 : first;
    if (rows < 1 || cols < 1 || rows > 50 || cols > 50) return plot_fail("subplot: %d x %d isn't a grid", rows, cols);
    if (first < 0 || last >= rows * cols || last < first) return plot_fail("subplot: position %d isn't on a %d x %d grid", n > 3 ? last + 1 : first + 1, rows, cols);
    if (last % cols < first % cols) { int c = last % cols; last += first % cols - c; first += c - first % cols; }
    f->last = NULL;
    f->last_count = 0;
    for (int i = 0; i < f->count; i++) {
        Axes* a = f->axes[i];
        if (a->rows == rows && a->cols == cols && a->first == first && a->last == last) { f->current = a; return 1; }
    }
    Axes* ax = new_axes(f, rows, cols, first, last);
    if (!ax) return plot_fail("out of memory");
    f->current = ax;
    return 1;
}

// ---------------------------------------------------------------------------
// Properties
// ---------------------------------------------------------------------------

// Splits "xlim" into axis 0 and "lim", or returns -1.
static int axis_property(const char* name, const char** rest) {
    if (name[0] < 'x' || name[0] > 'z' || strcmp(name, "zoom") == 0) return -1;
    *rest = name + 1;
    return name[0] - 'x';
}

static int set_axis(Axes* ax, int which, const char* name, const double* v, int n) {
    Axis* a = &ax->axis[which];
    char letter = (char)('x' + which);
    double first = n > 0 ? v[0] : 0;
    if (strcmp(name, "lim") == 0) {   // NaN leaves that end automatic, and no values leaves both.
        bool lo = n > 0 && !isnan(v[0]), hi = n > 1 && !isnan(v[1]);
        if (lo && hi && v[0] == v[1]) return plot_fail("%clim: the limits are both %g", letter, v[0]);
        if ((lo && !(fabs(v[0]) <= MAX_VALUE)) || (hi && !(fabs(v[1]) <= MAX_VALUE))) return plot_fail("%clim: the limits are too large", letter);
        if (a->log && ((lo && v[0] <= 0) || (hi && v[1] <= 0))) return plot_fail("%clim: a log axis needs limits above zero", letter);
        a->fixed_lo = lo;
        a->fixed_hi = hi;
        if (lo) a->set_lo = v[0];
        if (hi) a->set_hi = v[1];
        if (lo && hi && v[0] > v[1]) { a->set_lo = v[1]; a->set_hi = v[0]; a->reversed = true; }
        ax->moved = false;
    } else if (strcmp(name, "step") == 0) {
        if (n && !(first >= 0 && first <= MAX_VALUE)) return plot_fail("%cstep: the step must be above zero, not %g", letter, first);
        a->set_step = first;
        free(a->set_ticks);
        a->set_ticks = NULL;
        a->set_ticks_n = 0;
    } else if (strcmp(name, "ticks") == 0) {   // No values goes back to automatic.
        double* kept = NULL;
        if (n > MAX_TICKS) return plot_fail("%cticks: %d ticks is more than the limit of %d", letter, n, MAX_TICKS);
        for (int i = 0; i < n; i++) if (!(fabs(v[i]) <= MAX_VALUE)) return plot_fail("%cticks: tick %d isn't a number", letter, i + 1);
        for (int i = 1; i < n; i++) if (v[i] <= v[i - 1]) return plot_fail("%cticks: ticks must increase", letter);
        if (n && !(kept = malloc(n * sizeof(double)))) return plot_fail("out of memory");
        if (n) memcpy(kept, v, n * sizeof(double));
        free(a->set_ticks);
        a->set_ticks = kept;
        a->set_ticks_n = n;
        a->set_step = 0;
    } else if (strcmp(name, "ticklabels") == 0) free_list(&a->set_labels, &a->set_labels_n);   // Ready for new ones.
    else if (strcmp(name, "count") == 0) a->set_count = (int)clamp(first, 0, MAX_TICKS / 2);
    else if (strcmp(name, "minor") == 0) a->set_minor = (int)clamp(first, -1, 20);
    else if (strcmp(name, "log") == 0) {
        a->log = first != 0;
        if (a->log && ((a->fixed_lo && a->set_lo <= 0) || (a->fixed_hi && a->set_hi <= 0))) a->fixed_lo = a->fixed_hi = false;
    }
    else if (strcmp(name, "reverse") == 0) a->reversed = first != 0;
    else if (strcmp(name, "hide") == 0) a->hidden = first != 0;
    else if (strcmp(name, "mode") == 0) a->mode = (LimitMode)clamp(first, 0, 2);
    else return -1;
    return 1;
}

static int set_figure(Figure* f, const char* name, const double* v, int n) {
    double first = n > 0 ? v[0] : 0;
    bool on = n == 0 || first != 0;
    if (strcmp(name, "subplot") == 0) return set_subplot(f, v, n);
    if (strcmp(name, "clear") == 0) { clear_figure(f); return 1; }
    if (strcmp(name, "dark") == 0) { f->dark = on; return 1; }
    if (strcmp(name, "quality") == 0) { f->quality = (int)clamp(first, 1, 4); return 1; }
    if (strcmp(name, "font") == 0) {
        if (!(first >= 5 && first <= 100)) return plot_fail("font_size: %g isn't between 5 and 100", first);
        f->font = first;
        return 1;
    }
    if (strcmp(name, "size") == 0) {
        if (n != 2 || !(v[0] >= 50 && v[1] >= 50 && v[0] <= MAX_PIXELS && v[1] <= MAX_PIXELS)) return plot_fail("size: each side must be 50 to %d", MAX_PIXELS);
        f->width = (int)v[0];
        f->height = (int)v[1];
        return 1;
    }

    Axes* ax = current_axes(f);
    if (strcmp(name, "grid") == 0) { ax->grid = on; ax->grid_set = true; }
    else if (strcmp(name, "minorgrid") == 0) {
        ax->minor_grid = on;
        for (int i = 0; i < 3; i++) if (on && ax->axis[i].set_minor < 0 && !ax->axis[i].log) ax->axis[i].set_minor = 5;
    }
    else if (strcmp(name, "off") == 0) ax->off = on;
    else if (strcmp(name, "equal") == 0) ax->equal = on;
    else if (strcmp(name, "legend") == 0) ax->legend = on;
    else if (strcmp(name, "names") == 0) ax->name_next = 0;
    else if (strcmp(name, "colorbar") == 0) ax->colorbar = on;
    else if (strcmp(name, "clim") == 0) {
        if (n == 0) { ax->fixed_clim = false; return 1; }
        if (n != 2 || !(v[0] < v[1]) || !isfinite(v[0]) || !isfinite(v[1])) return plot_fail("clim: the first limit must be below the second");
        ax->fixed_clim = true;
        ax->clim_lo = v[0];
        ax->clim_hi = v[1];
    }
    else if (strcmp(name, "view") == 0) {
        if (n != 2 || !isfinite(v[0]) || !isfinite(v[1])) return plot_fail("view: give an azimuth and an elevation");
        ax->azimuth = fmod(v[0], 360);
        ax->elevation = clamp(v[1], -90, 90);
    }
    else if (strcmp(name, "zoom") == 0) {
        if (!(first > 0)) return plot_fail("zoom: it must be above zero, not %g", first);
        ax->zoom = clamp(first, 0.2, 20);
    }
    else return -1;
    return 1;
}

static int set_artist(Artist* a, const char* name, const double* v, int n) {
    double first = n > 0 ? v[0] : 0;
    bool on = n == 0 || first != 0;
    if (strcmp(name, "width") == 0) {
        if (!(first >= 0 && first <= 200)) return plot_fail("line_width: %g isn't between 0 and 200", first);
        a->width = first;
    } else if (strcmp(name, "markersize") == 0) {
        if (!(first >= 0 && first <= 500)) return plot_fail("marker_size: %g isn't between 0 and 500", first);
        a->size = first;
    } else if (strcmp(name, "alpha") == 0) {
        if (!(first >= 0 && first <= 1)) return plot_fail("alpha: %g isn't between 0 and 1", first);
        a->alpha = first;
    } else if (strcmp(name, "color") == 0 || strcmp(name, "edge") == 0) {
        if (n != 3) return plot_fail("%s: give red, green and blue, 0 to 255", name);
        Rgb c = {(unsigned char)clamp(v[0], 0, 255), (unsigned char)clamp(v[1], 0, 255), (unsigned char)clamp(v[2], 0, 255)};
        if (name[0] == 'c') { a->color = c; a->has_color = true; } else { a->edge = c; a->has_edge = true; }
    }
    else if (strcmp(name, "hollow") == 0) a->hollow = on;
    else if (strcmp(name, "lit") == 0) a->lit = on;
    else if (strcmp(name, "mip") == 0) a->mip = on;
    else if (strcmp(name, "barwidth") == 0) {
        if (!(first > 0)) return plot_fail("bar_width: it must be above zero, not %g", first);
        // 1 makes neighbouring bars, or groups of them, touch.
        if (a->kind == ART_BAR3) a->param[0] = clamp(first, 0.01, 1);
        if (a->kind == ART_BAR && a->param[0] > 0) {
            for (int i = 0; i < a->nx; i++) {
                double was = a->c[i], now = first * a->param[0] / a->param[2];
                a->x[i] += a->param[3] * (now - was);
                a->c[i] = now;
            }
        }
    }
    else if (strcmp(name, "opacity") == 0) { if (a->kind == ART_VOLUME) a->param[0] = clamp(first, 0, 100); }
    else if (strcmp(name, "threshold") == 0) { if (a->kind == ART_VOLUME) a->param[1] = clamp(first, 0, 0.999); }
    else if (strcmp(name, "arrowscale") == 0) { if (a->kind == ART_QUIVER) a->param[0] *= first; }
    else if (strcmp(name, "names") == 0) free_list(&a->names, &a->names_n);
    else return -1;
    return 1;
}

static int set_values(Figure* f, const char* name, const double* v, int n) {
    const char* rest;
    int which = axis_property(name, &rest), ok = -1;
    if (strncmp(name, "item.", 5) == 0) {   // The things the last plotting call added.
        if (!f->last) return plot_fail("%s: nothing has been plotted on these axes yet", name + 5);
        Axes* ax = f->current;
        for (int i = ax->count - f->last_count; i < ax->count; i++) {
            ok = set_artist(ax->artists[i], name + 5, v, n);
            if (ok != 1) break;
        }
    } else if (which >= 0) {
        ok = set_axis(current_axes(f), which, rest, v, n);
    } else {
        ok = set_figure(f, name, v, n);
    }
    return ok < 0 ? plot_fail("'%s' isn't a property", name) : ok;
}

intptr_t mplot_set(int fig, const char* property, const void* values) {
    Figure* f = need_figure(fig);
    if (!f) return 0;
    int n;
    double* v = read_array(values, &n);
    int ok = set_values(f, property, v, n);
    free(v);
    return ok;
}

static bool named_artist(const Artist* a) { return a->kind != ART_TEXT && a->kind != ART_TEXT3; }

static int set_words(Figure* f, const char* name, const char* text) {
    if (strcmp(name, "suptitle") == 0) { replace_text(&f->title, text); return 1; }
    if (strcmp(name, "name") == 0) { replace_text(&f->name, text); return 1; }
    Axes* ax = current_axes(f);
    const char* rest;
    int which = axis_property(name, &rest);
    if (which >= 0) {
        Axis* a = &ax->axis[which];
        if (strcmp(rest, "label") == 0) { replace_text(&ax->axis_label[which], text); return 1; }
        if (strcmp(rest, "ticklabel") == 0) return push_text(&a->set_labels, &a->set_labels_n, text);
        if (strcmp(rest, "format") == 0) {
            if (strlen(text) >= TICK_LABEL - 8 || !format_valid(text)) return plot_fail("%cformat: '%s' needs one number, such as \"%%.2f\", or be percent, si, comma or sci", name[0], text);
            strcpy(a->format, text);
            return 1;
        }
        return plot_fail("'%s' isn't a text property", name);
    }
    if (strcmp(name, "title") == 0) { replace_text(&ax->title, text); return 1; }
    if (strcmp(name, "colorbar") == 0) { ax->colorbar = true; replace_text(&ax->colorbar_label, text); return 1; }
    if (strcmp(name, "colormap") == 0) {
        int map = find_colormap(text);
        if (map < 0) {
            char all[256] = "";
            for (int i = 0; i < colormap_count(); i++) { if (i) strcat(all, ", "); strcat(all, colormap_name(i)); }
            return plot_fail("colormap: '%s' isn't one of %s", text, all);
        }
        ax->colormap = map;
        return 1;
    }
    if (strcmp(name, "legend") == 0) {
        static const char* places[] = {"best", "north", "south", "east", "west", "northeast", "northwest", "southeast", "southwest", "center", "outside"};
        for (size_t i = 0; i < sizeof(places) / sizeof(places[0]); i++) {
            if (strcmp(text, places[i]) == 0) { strcpy(ax->legend_at, text); ax->legend = true; return 1; }
        }
        return plot_fail("legend: '%s' isn't a place, such as best, northeast, south or outside", text);
    }
    if (strcmp(name, "nextname") == 0) {   // Names each thing in turn, as legend([...]) does.
        ax->legend = true;
        while (ax->name_next < ax->count) {
            Artist* a = ax->artists[ax->name_next++];
            if (named_artist(a)) { replace_text(&a->label, text); return 1; }
        }
        return plot_fail("legend: there are more names than things plotted");
    }
    if (strncmp(name, "item.", 5) != 0) return plot_fail("'%s' isn't a text property", name);

    name += 5;
    if (!f->last) return plot_fail("%s: nothing has been plotted on these axes yet", name);
    for (int i = ax->count - f->last_count; i < ax->count; i++) {
        Artist* a = ax->artists[i];
        Rgb c;
        if (strcmp(name, "label") == 0) {
            replace_text(&a->label, text);
            if (named_artist(a)) ax->legend = true;
            break;
        }
        if (strcmp(name, "name") == 0) { push_text(&a->names, &a->names_n, text); break; }
        if (strcmp(name, "style") == 0) { if (!parse_format(text, a)) return plot_fail("style: '%s' isn't a line style, marker or colour", text); continue; }
        if (strcmp(name, "shading") == 0) {
            if (strcmp(text, "faceted") == 0) a->shading = SHADE_FACETED;
            else if (strcmp(text, "flat") == 0) a->shading = SHADE_FLAT;
            else if (strcmp(text, "interp") == 0) a->shading = SHADE_INTERP;
            else return plot_fail("shading: '%s' isn't faceted, flat or interp", text);
            continue;
        }
        if (strcmp(name, "color") != 0 && strcmp(name, "edge") != 0) return plot_fail("'%s' isn't a text property", name);
        if (!parse_color(text, &c)) return plot_fail("%s: '%s' isn't a colour; use a name or #rrggbb", name, text);
        if (name[0] == 'c') { a->color = c; a->has_color = true; } else { a->edge = c; a->has_edge = true; }
    }
    return 1;
}

intptr_t mplot_set_text(int fig, const char* property, const char* text) {
    Figure* f = need_figure(fig);
    return f ? set_words(f, property, text ? text : "") : 0;
}

// Returns how many values there are, and points at them.
static int get_values(Figure* f, const char* name, const double** out) {
    static double v[4];
    *out = v;
    if (strcmp(name, "size") == 0) { v[0] = f->width; v[1] = f->height; return 2; }
    if (strcmp(name, "axes") == 0) { v[0] = f->count; return 1; }
    Axes* ax = current_axes(f);
    if (strcmp(name, "count") == 0) { v[0] = ax->count; return 1; }
    if (strcmp(name, "view") == 0) { v[0] = ax->azimuth; v[1] = ax->elevation; return 2; }
    if (strcmp(name, "zoom") == 0) { v[0] = ax->zoom; return 1; }
    if (strcmp(name, "clim") == 0) { color_range(ax, &v[0], &v[1]); return 2; }
    if (strcmp(name, "item.x") == 0) { *out = f->last ? f->last->x : NULL; return f->last ? f->last->nx : 0; }
    if (strcmp(name, "item.y") == 0) { *out = f->last ? f->last->y : NULL; return f->last ? f->last->ny : 0; }
    layout_figure(f);
    if (strcmp(name, "position") == 0) { v[0] = ax->x0; v[1] = ax->y0; v[2] = ax->x1; v[3] = ax->y1; return 4; }
    const char* rest;
    int which = axis_property(name, &rest);
    if (which < 0) return -1;
    Axis* a = &ax->axis[which];
    if (strcmp(rest, "lim") == 0) { v[0] = a->lo; v[1] = a->hi; return 2; }
    if (strcmp(rest, "step") == 0) { v[0] = a->ticks.step; return 1; }
    if (strcmp(rest, "ticks") == 0) { *out = a->ticks.at; return a->ticks.n; }
    if (strcmp(rest, "minor") == 0) { *out = a->ticks.minor; return a->ticks.minor_n; }
    return -1;
}

intptr_t mplot_get(int fig, const char* property, void* out) {
    Figure* f = need_figure(fig);
    if (!f) return 0;
    const double* v;
    int n = get_values(f, property, &v);
    if (n < 0) return plot_fail("'%s' isn't a property", property);
    for (int i = 0; i < n; i++) if (!write_array(out, i, v[i])) break;
    return n;
}

const char* mplot_get_text(int fig, const char* property, int index) {
    Figure* f = need_figure(fig);
    if (!f) return "";
    if (strcmp(property, "name") == 0) return f->name ? f->name : "";
    if (strcmp(property, "suptitle") == 0) return f->title ? f->title : "";
    Axes* ax = current_axes(f);
    if (strcmp(property, "title") == 0) return ax->title ? ax->title : "";
    const char* rest;
    int which = axis_property(property, &rest);
    if (which >= 0) {
        layout_figure(f);
        const Axis* a = &ax->axis[which];
        if (strcmp(rest, "ticklabel") == 0) return index >= 0 && index < a->ticks.n ? a->ticks.label[index] : "";
        if (strcmp(rest, "note") == 0) return a->ticks.note;
        if (strcmp(rest, "label") == 0) return ax->axis_label[which] ? ax->axis_label[which] : "";
    }
    plot_fail("'%s' isn't a text property", property);
    return "";
}

intptr_t mplot_add(int fig, const char* kind, const void* a, const void* b, const void* c, const void* d, const char* format) {
    Figure* f = need_figure(fig);
    return f ? add_artist(f, kind, a, b, c, d, format) : 0;
}

// ---------------------------------------------------------------------------
// Drawing and input
// ---------------------------------------------------------------------------

static int render(int fig, unsigned char* rgb, int w, int h) {
    Figure* f = need_figure(fig);
    if (!f) return 0;
    if (w < 1 || h < 1 || w > MAX_PIXELS || h > MAX_PIXELS) return plot_fail("render: a picture can't be %d x %d", w, h);
    f->drawn_w = w;
    f->drawn_h = h;
    return draw_figure(f, rgb, w, h) ? 1 : plot_fail("out of memory");
}

intptr_t mplot_render(int fig, void* rgb, int width, int height) {
    int room = array_length(rgb);
    if ((double)width * height * 3 > room) return plot_fail("render: %d x %d needs %.0f values but the array has %d", width, height, (double)width * height * 3, room);
    if (is_byte_array(rgb)) return render(fig, rgb, width, height);
    // A plain list, such as list(n) makes, holds a double for each byte.
    intptr_t picture = mplot_draw(fig, width, height);
    for (int i = 0; picture && i < width * height * 3; i++) {
        if (!write_array(rgb, i, ((unsigned char*)picture)[i])) return plot_fail("render: the picture must go into a u8[]");
    }
    return picture != 0;
}

intptr_t mplot_draw(int fig, int width, int height) {
    Figure* f = need_figure(fig);
    if (!f || width < 1 || height < 1 || width > MAX_PIXELS || height > MAX_PIXELS) return 0;
    if (width * height * 3 > f->picture_size) {
        unsigned char* grown = realloc(f->picture, (size_t)width * height * 3);
        if (!grown) return plot_fail("out of memory");
        f->picture = grown;
        f->picture_size = width * height * 3;
    }
    return render(fig, f->picture, width, height) ? (intptr_t)f->picture : 0;
}

static int save(int fig, const char* path) {
    Figure* f = need_figure(fig);
    if (!f) return 0;
    size_t n = strlen(path);
    if (n < 4 || (strcmp(path + n - 4, ".png") != 0 && strcmp(path + n - 4, ".PNG") != 0)) return plot_fail("save: '%s' must end in .png", path);
    int w = f->width * 2, h = f->height * 2;   // Twice the size, so it's sharp in documents.
    if (w > MAX_PIXELS || h > MAX_PIXELS) { w /= 2; h /= 2; }
    int was_w = f->drawn_w, was_h = f->drawn_h;
    bool was_dragging = f->dragging;
    unsigned char* rgb = malloc((size_t)w * h * 3);
    f->dragging = false;
    int ok = rgb ? render(fig, rgb, w, h) : plot_fail("out of memory");
    if (ok && !write_png(path, rgb, w, h)) ok = plot_fail("save: can't write %s", path);
    free(rgb);
    f->dragging = was_dragging;
    f->drawn_w = was_w;   // What's in the window hasn't changed.
    f->drawn_h = was_h;
    return ok;
}

intptr_t mplot_save(int fig, const char* path) { return save(fig, path ? path : ""); }

intptr_t mplot_interact(int fig, const void* state) {
    Figure* f = find_figure(fig);
    if (!f) return 0;
    int n;
    double* v = read_array(state, &n);
    int changed = v ? interact(f, v, n) : 0;
    free(v);
    return changed;
}

intptr_t mplot_headless(int fig) {
    const char* to = getenv("MYLO_PLOT_HEADLESS");
    if (!to || !to[0] || strcmp(to, "0") == 0) return 0;
    Figure* f = need_figure(fig);
    if (!f) return 1;
    if (strcmp(to, "1") == 0) {
        unsigned char* rgb = malloc((size_t)f->width * f->height * 3);
        if (rgb) render(fig, rgb, f->width, f->height);
        free(rgb);
        return 1;
    }
    char path[1024];
    snprintf(path, sizeof(path), "%s/figure%d.png", to, fig);
    save(fig, path);
    return 1;
}

// ---------------------------------------------------------------------------
// For other libraries
// ---------------------------------------------------------------------------

static int api_size(int fig, int* w, int* h) {
    Figure* f = find_figure(fig);
    if (!f) return 0;
    *w = f->width;
    *h = f->height;
    return 1;
}

static int api_next(int fig) {
    for (int i = fig; i < MAX_FIGURES; i++) if (figures[i]) return i + 1;
    return 0;
}

static int api_interact(int fig, const double* state, int n) { Figure* f = find_figure(fig); return f ? interact(f, state, n) : 0; }
static int api_set(int fig, const char* name, const double* v, int n) { Figure* f = need_figure(fig); return f ? set_values(f, name, v, n) : 0; }
static int api_get(int fig, const char* name, double* out, int room) {
    Figure* f = find_figure(fig);
    const double* v;
    int n = f ? get_values(f, name, &v) : -1;
    for (int i = 0; i < n && i < room; i++) out[i] = v[i];
    return n;
}
static int api_set_text(int fig, const char* name, const char* text) { return (int)mplot_set_text(fig, name, text); }

intptr_t mplot_next(int fig) { return api_next(fig < 0 ? 0 : fig); }

intptr_t mplot_math(const char* name, const void* in, void* out) {
    static const struct { const char* name; double (*fn)(double); } functions[] = {
        {"exp", exp}, {"log", log}, {"log10", log10}, {"sqrt", sqrt}, {"abs", fabs}, {"sin", sin}, {"cos", cos}, {"tan", tan}, {"tanh", tanh},
    };
    int n;
    double* v = read_array(in, &n);
    for (size_t k = 0; k < sizeof(functions) / sizeof(functions[0]); k++) {
        if (strcmp(name, functions[k].name) != 0) continue;
        for (int i = 0; i < n; i++) if (!write_array(out, i, functions[k].fn(v[i]))) break;
        free(v);
        return 1;
    }
    free(v);
    return plot_fail("'%s' isn't a function", name);
}

intptr_t mplot_api(void) {
    static const MplotApi api = {MPLOT_API_VERSION, api_size, api_next, render, api_interact, api_set, api_get, api_set_text, mplot_get_text, save};
    return (intptr_t)&api;
}
