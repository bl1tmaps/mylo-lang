// Turns mouse and key input into changes to the axes under the mouse.
//
//   Drag                pan a 2D plot, turn a 3D one
//   Drag, right button  zoom, about the point where the drag began
//   Wheel, + and -      zoom
//   Arrow keys          pan or turn
//   Home                back to where it started; every plot, if the mouse isn't over one
//   G                   grid on or off

#include "plot_figure.h"

#include <math.h>

static void remember(Axes* ax) {
    if (ax->moved) return;
    ax->moved = true;
    for (int i = 0; i < 3; i++) {
        ax->home_fixed[i][0] = ax->axis[i].fixed_lo;
        ax->home_fixed[i][1] = ax->axis[i].fixed_hi;
        ax->home_lo[i] = ax->axis[i].set_lo;
        ax->home_hi[i] = ax->axis[i].set_hi;
    }
    ax->home_azimuth = ax->azimuth;
    ax->home_elevation = ax->elevation;
    ax->home_zoom = ax->zoom;
}

static void go_home(Axes* ax) {
    if (!ax->moved) return;
    ax->moved = false;
    for (int i = 0; i < 3; i++) {
        ax->axis[i].fixed_lo = ax->home_fixed[i][0];
        ax->axis[i].fixed_hi = ax->home_fixed[i][1];
        ax->axis[i].set_lo = ax->home_lo[i];
        ax->axis[i].set_hi = ax->home_hi[i];
    }
    ax->azimuth = ax->home_azimuth;
    ax->elevation = ax->home_elevation;
    ax->zoom = ax->home_zoom;
}

// Shows the part of an axis between two places, where 0 and 1 are its current ends.
static void show_part(Axis* a, double from, double to) {
    double p = axis_value(a, from), q = axis_value(a, to), lo = fmin(p, q), hi = fmax(p, q);
    if (!isfinite(lo) || !isfinite(hi) || (a->log && lo <= 0)) return;
    // Stop before doubles run out of digits.
    if (hi - lo < fmax(fabs(lo), fabs(hi)) * 1e-11 || hi - lo > MAX_VALUE || hi - lo < 1e-270 || (a->log && hi / lo < 1.0001)) return;
    a->fixed_lo = a->fixed_hi = true;
    a->set_lo = a->lo = lo;
    a->set_hi = a->hi = hi;
}

static void pan(Axes* ax, double dx, double dy) {   // In fractions of the axes.
    remember(ax);
    if (ax->is3d) {
        ax->azimuth = fmod(ax->azimuth - dx * 200, 360);
        ax->elevation = clamp(ax->elevation + dy * 200, -90, 90);
        return;
    }
    show_part(&ax->axis[0], -dx, 1 - dx);
    show_part(&ax->axis[1], dy, 1 + dy);
}

static void zoom(Axes* ax, double factor, double fx, double fy) {   // fx and fy stay where they are.
    remember(ax);
    if (ax->is3d) { ax->zoom = clamp(ax->zoom * factor, 0.2, 20); return; }
    show_part(&ax->axis[0], fx - fx / factor, fx + (1 - fx) / factor);
    show_part(&ax->axis[1], fy - fy / factor, fy + (1 - fy) / factor);
}

int interact(Figure* f, const double* state, int n) {
    double v[MPLOT_STATE_COUNT] = {0};
    for (int i = 0; i < n && i < MPLOT_STATE_COUNT; i++) v[i] = state[i];
    double x = v[MPLOT_MOUSE_X], y = v[MPLOT_MOUSE_Y];
    bool left = v[MPLOT_LEFT] != 0, right = v[MPLOT_RIGHT] != 0;
    int key = (int)v[MPLOT_KEY], changed = 0;
    if (!isfinite(x) || !isfinite(y) || f->drawn_w <= 0 || f->drawn_h <= 0) return 0;
    x *= f->drawn_w;
    y *= f->drawn_h;

    if (!left && !right && !f->pressed && v[MPLOT_WHEEL] == 0 && key == MPLOT_KEY_NONE) return 0;
    relayout(f, f->drawn_w, f->drawn_h);   // The script may have saved or measured it at another size.

    Axes* under = NULL;
    for (int i = 0; i < f->count; i++) {
        Axes* a = f->axes[i];
        if (x >= a->x0 && x <= a->x1 && y >= a->y0 && y <= a->y1) under = a;
    }
    if (!left && !right) {
        // Letting go draws it again at full quality.
        if (f->dragging) { f->dragging = false; changed = 1; }
        f->drag_axes = NULL;
        f->pressed = false;
    } else if (!f->pressed) {
        // A drag belongs to the axes it starts in.
        f->pressed = true;
        f->drag_axes = under && !under->off ? under : NULL;
        f->drag_x = f->from_x = x;
        f->drag_y = f->from_y = y;
    } else if (f->drag_axes && (x != f->drag_x || y != f->drag_y)) {
        Axes* a = f->drag_axes;
        double w = a->x1 - a->x0, h = a->y1 - a->y0, dx = (x - f->drag_x) / w, dy = (y - f->drag_y) / h;
        if (right) zoom(a, exp((dx - dy) * 2), (f->from_x - a->x0) / w, (a->y1 - f->from_y) / h);
        else pan(a, dx, dy);
        f->drag_x = x;
        f->drag_y = y;
        f->dragging = a->is3d;
        changed = 1;
    }

    Axes* target = under ? under : f->current;
    if (!target) return changed;
    double fx = under ? (x - target->x0) / (target->x1 - target->x0) : 0.5, fy = under ? (target->y1 - y) / (target->y1 - target->y0) : 0.5;
    if (v[MPLOT_WHEEL] != 0 && under && !under->off) { zoom(target, pow(1.15, clamp(v[MPLOT_WHEEL], -5, 5)), fx, fy); changed = 1; }
    if (key == MPLOT_KEY_NONE) return changed;
    switch (key) {
        case MPLOT_KEY_HOME:
            if (under) go_home(under);
            else for (int i = 0; i < f->count; i++) go_home(f->axes[i]);
            break;
        case MPLOT_KEY_GRID: target->grid = !target->grid; target->grid_set = true; break;
        case MPLOT_KEY_IN: zoom(target, 1.25, fx, fy); break;
        case MPLOT_KEY_OUT: zoom(target, 0.8, fx, fy); break;
        case MPLOT_KEY_LEFT: pan(target, target->is3d ? -0.05 : 0.1, 0); break;
        case MPLOT_KEY_RIGHT: pan(target, target->is3d ? 0.05 : -0.1, 0); break;
        case MPLOT_KEY_UP: pan(target, 0, target->is3d ? 0.025 : 0.1); break;
        case MPLOT_KEY_DOWN: pan(target, 0, target->is3d ? -0.025 : -0.1); break;
        default: return changed;
    }
    return 1;
}
