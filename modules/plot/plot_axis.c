#include "plot_axis.h"
#include "plot_raster.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// How steps are chosen
//
//   1. Steps are 1, 2 or 5 times a power of ten, so labels are numbers people count in.
//   2. The step is the smallest whose labels fit. They're formatted and measured, not estimated,
//      so wide labels such as 12000 get wider spacing than 1, 2, 3.
//   3. There are never more than ten steps. If 5 leaves under four, 2.5 is tried.
//   4. Automatic limits widen to whole steps. Each step is tried with the limits it would give, so
//      the two always agree.
//   5. Ticks are whole multiples of the step, not a running sum, so zero is exactly 0.
//   6. Labels share decimals worked out from the step. Large and small values share a factor such
//      as ×10³, and long values that barely change share an offset.

#define MAX_STEPS 10

static double power10(int e) { return e >= 0 ? pow(10, e) : 1 / pow(10, -e); }

// The next step up in the 1, 2, 5 sequence, kept as a digit and exponent so it stays exact.
typedef struct { int digit, exp; } Step;
static double step_value(Step s) { return s.exp >= 0 ? s.digit * pow(10, s.exp) : s.digit / pow(10, -s.exp); }
static Step step_up(Step s) {
    if (s.digit == 1) s.digit = 2;
    else if (s.digit == 2) s.digit = 5;
    else { s.digit = 1; s.exp++; }
    return s;
}

static Step step_covering(double range, int most) {
    Step s = {1, (int)floor(log10(range / most)) - 1};
    while (step_value(s) * most < range * (1 - 1e-9)) s = step_up(s);
    return s;
}

double nice_step(double range, int most) {
    if (!(range > 0) || !isfinite(range) || most < 1) return 1;
    Step s = step_covering(range, most);
    double step = step_value(s);
    if (s.digit == 5 && range / step < 3.999 && range / (step / 2) <= most) return step / 2;
    return step;
}

// ---------------------------------------------------------------------------
// Labels
// ---------------------------------------------------------------------------

bool format_valid(const char* f) {
    static const char* names[] = {"", "percent", "si", "comma", "sci"};
    for (int i = 0; i < 5; i++) if (strcmp(f, names[i]) == 0) return true;
    // Exactly one number, as the format is handed to snprintf.
    int numbers = 0;
    for (; *f; f++) {
        if (*f != '%') continue;
        f++;
        if (*f == '%') continue;
        while (*f && strchr("-+ 0#", *f)) f++;
        int digits = 0;
        while (*f >= '0' && *f <= '9') { f++; digits++; }
        if (digits > 2) return false;
        if (*f == '.') { f++; digits = 0; while (*f >= '0' && *f <= '9') { f++; digits++; } if (digits > 2) return false; }
        if (!*f || !strchr("dfFgGeE", *f)) return false;
        numbers++;
    }
    return numbers == 1;
}

static void trim_zeros(char* s) {
    char* dot = strchr(s, '.');
    if (!dot) return;
    char* end = s + strlen(s);
    while (end > dot + 1 && end[-1] == '0') *--end = '\0';
    if (end == dot + 1) *dot = '\0';
}

// Strings like "-0.00" read as an error, so the sign goes when nothing else is left.
static void drop_negative_zero(char* s) {
    if (s[0] == '-' && strspn(s + 1, "0.") == strlen(s + 1)) memmove(s, s + 1, strlen(s));
}

void format_value(char* out, int size, const char* format, double v) {
    if (strcmp(format, "percent") == 0) {
        snprintf(out, size, "%.6g%%", v * 100);
    } else if (strcmp(format, "si") == 0) {
        static const char* units[] = {"p", "n", "µ", "m", "", "k", "M", "G", "T"};
        int k = v == 0 ? 0 : (int)floor(log10(fabs(v)) / 3 + 1e-9);
        if (k < -4) k = -4;
        if (k > 4) k = 4;
        snprintf(out, size, "%.4g%s", v / power10(3 * k), units[k + 4]);
    } else if (strcmp(format, "comma") == 0) {
        char digits[64];
        snprintf(digits, sizeof(digits), "%.6f", v);
        trim_zeros(digits);
        drop_negative_zero(digits);
        int whole = (int)strcspn(digits, "."), o = 0;
        for (int i = 0; digits[i] && o < size - 2; i++) {
            if (i > 0 && i < whole && (whole - i) % 3 == 0 && digits[i - 1] != '-') out[o++] = ',';
            out[o++] = digits[i];
        }
        out[o] = '\0';
    } else if (strcmp(format, "sci") == 0) {
        snprintf(out, size, "%.3e", v);
        char* e = strchr(out, 'e');
        int exp = atoi(e + 1);
        *e = '\0';
        trim_zeros(out);
        snprintf(out + strlen(out), size - strlen(out), "e%d", exp);
    } else {
        // %d is how people ask for whole numbers, but ticks are doubles.
        char f[TICK_LABEL + 4];
        int o = 0;
        for (int i = 0; format[i] && o < (int)sizeof(f) - 4; i++) {
            if (format[i] == '%' && format[i + 1] == '%') { f[o++] = '%'; f[o++] = '%'; i++; continue; }
            bool in_number = false;
            for (int j = i - 1; j >= 0 && !in_number; j--) {
                if (format[j] == '%') { in_number = true; break; }
                if (!strchr("-+ 0#123456789.", format[j])) break;
            }
            if (format[i] == 'd' && in_number) { f[o++] = '.'; f[o++] = '0'; f[o++] = 'f'; }
            else f[o++] = format[i];
        }
        f[o] = '\0';
        snprintf(out, size, f, v);
    }
    drop_negative_zero(out);
}

// Decimals needed to write a step exactly: 0.25 needs two.
static int step_decimals(double step) {
    for (int d = 0; d < 15; d++) {
        double scaled = step * power10(d);
        if (fabs(scaled - floor(scaled + 0.5)) < 1e-6 * fmax(1, scaled) && scaled > 0.5) return d;
    }
    return 15;
}

// Writes exponents the way people do: 3 becomes ³.
static void superscript(char* out, int n) {
    static const char* digits[] = {"⁰", "¹", "²", "³", "⁴", "⁵", "⁶", "⁷", "⁸", "⁹"};
    char plain[16];
    snprintf(plain, sizeof(plain), "%d", n);
    for (char* p = plain; *p; p++) strcat(out, *p == '-' ? "⁻" : digits[*p - '0']);
}

static void label_ticks(const Axis* a, Ticks* t) {
    t->note[0] = '\0';
    if (t->n == 0) return;
    double largest = fmax(fabs(a->lo), fabs(a->hi)), step = t->step, offset = 0;
    int factor = 0;
    if (a->format[0] == '\0' && !a->set_labels && largest > 0) {
        if (step > 0) {
            // Long values that barely change are easier to read as an offset and a small number.
            double span = a->hi - a->lo;
            if (log10(largest / step) >= 6 && largest / span > 1000) {
                double unit = power10((int)ceil(log10(span)) + 1);
                offset = floor(a->lo / unit) * unit;
                largest = fmax(fabs(a->lo - offset), fabs(a->hi - offset));
            }
        }
        if (largest >= 1e5 || largest < 1e-3 * (1 - 1e-9)) factor = 3 * (int)floor(log10(largest) / 3 + 1e-9);
        if (factor) { snprintf(t->note, TICK_LABEL, "×10"); superscript(t->note, factor); }
        if (offset != 0) {
            char num[TICK_LABEL];
            format_value(num, sizeof(num), "comma", offset);
            snprintf(t->note + strlen(t->note), TICK_LABEL - strlen(t->note), "%s%s%s", factor ? "  " : "", offset > 0 ? "+" : "", num);
        }
    }
    double unit = power10(factor);
    int decimals = step > 0 ? step_decimals(step / unit) : -1;
    for (int i = 0; i < t->n; i++) {
        if (a->set_labels) { snprintf(t->label[i], TICK_LABEL, "%s", i < a->set_labels_n ? a->set_labels[i] : ""); continue; }
        if (a->format[0]) { format_value(t->label[i], TICK_LABEL, a->format, t->at[i]); continue; }
        double v = (t->at[i] - offset) / unit;
        if (decimals >= 0) {
            snprintf(t->label[i], TICK_LABEL, "%.*f", decimals, v);
            trim_zeros(t->label[i]);
        } else {
            snprintf(t->label[i], TICK_LABEL, "%.5g", v);
        }
        drop_negative_zero(t->label[i]);
    }
}

// ---------------------------------------------------------------------------
// Ticks
// ---------------------------------------------------------------------------

static void step_ticks(const Axis* a, Ticks* t, double step) {
    t->n = 0;
    t->step = step;
    double first = ceil(a->lo / step - 1e-6), last = floor(a->hi / step + 1e-6);
    // A step far too small for the limits becomes a whole multiple of itself, so ticks still land on it.
    if (last - first + 1 > MAX_TICKS) {
        double skip = nice_step(last - first, MAX_TICKS / 2);
        step *= fmax(1, ceil(skip));
        t->step = step;
        first = ceil(a->lo / step - 1e-6);
        last = floor(a->hi / step + 1e-6);
    }
    for (double k = first; k <= last && t->n < MAX_TICKS; k++) t->at[t->n++] = k == 0 ? 0 : k * step;
}

static bool whole(double v) { return fabs(v - floor(v + 0.5)) < 1e-9; }

// The space the widest label needs, compared with the space between ticks, in pixels.
static bool labels_fit(const Axis* a, const Ticks* t, double length, double font, bool along) {
    for (int i = 0; i + 1 < t->n; i++) {
        double gap = fabs(axis_place(a, t->at[i + 1]) - axis_place(a, t->at[i])) * length;
        double need = along ? (text_width(t->label[i], font) + text_width(t->label[i + 1], font)) / 2 + font * 0.9 : font * 2.0;
        if (gap < need) return false;
    }
    return true;
}

// Places ticks at a step. Automatic limits move out to the nearest ones, and the rest stay put.
static void try_step(Axis* a, double lo, double hi, double step) {
    if (a->mode == LIMITS_TICKS && !a->log) {
        if (!a->fixed_lo && !a->sticky_lo) lo = floor(lo / step + 1e-6) * step;
        if (!a->fixed_hi && !a->sticky_hi) hi = ceil(hi / step - 1e-6) * step;
    }
    a->lo = lo == 0 ? 0 : lo;   // Not -0.
    a->hi = hi == 0 ? 0 : hi;
    step_ticks(a, &a->ticks, step);
    label_ticks(a, &a->ticks);
}

static void auto_ticks(Axis* a, double length, double font, bool along) {
    Ticks* t = &a->ticks;
    double lo = a->lo, hi = a->hi, fallback = 0;
    int most = a->set_count > 0 ? a->set_count : MAX_STEPS;
    Step s = step_covering(hi - lo, most);
    if (a->whole && step_value(s) < 1) s = (Step){1, 0};
    for (int tries = 0; tries < 12; tries++, s = step_up(s)) {
        double step = step_value(s);
        try_step(a, lo, hi, step);
        // Moving the limits out can add steps, so count them again.
        if ((a->hi - a->lo) / step > most + 1e-6) continue;
        if (!labels_fit(a, t, length, font, along)) {
            // With hardly any room, one of three labels may have to go.
            if (t->n <= 3 && fallback == 0) fallback = step;
            continue;
        }
        if (s.digit == 5 && (a->hi - a->lo) / step < 3.999 && !(a->whole && s.exp < 1)) {
            try_step(a, lo, hi, step / 2);
            if ((a->hi - a->lo) / (step / 2) > most + 1e-6 || !labels_fit(a, t, length, font, along)) try_step(a, lo, hi, step);
        }
        return;
    }
    if (fallback > 0) try_step(a, lo, hi, fallback);
}

static void log_ticks(Axis* a, double length, double font, bool along) {
    Ticks* t = &a->ticks;
    double lo = log10(a->lo), hi = log10(a->hi);
    int first = (int)ceil(lo - 1e-9), last = (int)floor(hi + 1e-9);
    t->step = 0;
    if (last - first < 1) {
        // Under a decade or so, powers of ten would leave one tick, so use 1, 2, 5 or even steps.
        t->n = 0;
        for (int e = first - 1; e <= last + 1; e++) {
            for (int d = 1; d <= 5; d += d == 1 ? 1 : 3) {
                double v = d * power10(e);
                if (v >= a->lo * (1 - 1e-9) && v <= a->hi * (1 + 1e-9) && t->n < MAX_TICKS) t->at[t->n++] = v;
            }
        }
        if (t->n < 3) { auto_ticks(a, length, font, along); return; }
        label_ticks(a, t);
        return;
    }
    for (int every = 1; every < 1000; every++) {
        t->n = 0;
        for (int e = first; e <= last; e++) {
            if (e % every == 0 && t->n < MAX_TICKS) t->at[t->n++] = power10(e);
        }
        t->note[0] = '\0';
        for (int i = 0; i < t->n; i++) {
            if (a->format[0]) { format_value(t->label[i], TICK_LABEL, a->format, t->at[i]); continue; }
            strcpy(t->label[i], "10");
            superscript(t->label[i], (int)floor(log10(t->at[i]) + 0.5));
        }
        if (t->n <= MAX_STEPS + 2 && labels_fit(a, t, length, font, along)) break;
        if (t->n <= 2) break;
    }
}

static void minor_ticks(Axis* a) {
    Ticks* t = &a->ticks;
    int cap = (int)(sizeof(t->minor) / sizeof(t->minor[0]));
    t->minor_n = 0;
    if (a->set_minor == 0) return;
    if (a->log && t->step == 0 && a->set_minor < 0 && !a->set_ticks) {
        for (int e = (int)floor(log10(a->lo)); e <= (int)ceil(log10(a->hi)); e++) {
            for (int d = 2; d < 10; d++) {
                double v = d * power10(e);
                if (v > a->lo && v < a->hi && t->minor_n < cap) t->minor[t->minor_n++] = v;
            }
        }
        return;
    }
    if (a->set_minor < 2 || t->step <= 0) return;
    double step = t->step / a->set_minor;
    for (double k = ceil(a->lo / step - 1e-6); k <= floor(a->hi / step + 1e-6) && t->minor_n < cap; k++) {
        if (!whole(k / a->set_minor)) t->minor[t->minor_n++] = k * step;
    }
}

static bool within(const Axis* a, double v) {
    double slack = (a->hi - a->lo) * 1e-9;
    return v >= a->lo - slack && v <= a->hi + slack;
}

static void exact_ticks(Axis* a, const double* at, char** labels, int labels_n, int n) {
    Ticks* t = &a->ticks;
    t->n = 0;
    t->step = 0;
    int kept[MAX_TICKS];
    for (int i = 0; i < n && t->n < MAX_TICKS; i++) {
        if (!within(a, at[i])) continue;
        kept[t->n] = i;
        t->at[t->n++] = at[i];
    }
    // Evenly spaced ticks can share decimals, as automatic ones do.
    if (t->n > 1) {
        double step = t->at[1] - t->at[0];
        bool even = step > 0 && !a->log;
        for (int i = 2; i < t->n && even; i++) even = fabs(t->at[i] - t->at[i - 1] - step) < step * 1e-6;
        if (even && step_decimals(step) <= 6 && whole(t->at[0] * power10(step_decimals(step)))) t->step = step;
    }
    label_ticks(a, t);
    if (labels) for (int i = 0; i < t->n; i++) snprintf(t->label[i], TICK_LABEL, "%s", kept[i] < labels_n ? labels[kept[i]] : "");
}

static void choose_ticks(Axis* a, double length, double font, bool along) {
    Ticks* t = &a->ticks;
    t->slanted = false;
    t->note[0] = '\0';
    t->n = 0;
    t->step = 0;
    if (a->set_ticks) exact_ticks(a, a->set_ticks, a->set_labels, a->set_labels_n, a->set_ticks_n);
    else if (a->set_step > 0 && !a->log) {
        try_step(a, a->lo, a->hi, a->set_step);
    }
    else if (a->log) {
        if (a->mode == LIMITS_TICKS && !a->fixed_lo) a->lo = power10((int)floor(log10(a->lo) + 1e-6));
        if (a->mode == LIMITS_TICKS && !a->fixed_hi) a->hi = power10((int)ceil(log10(a->hi) - 1e-6));
        log_ticks(a, length, font, along);
    }
    else if (a->categories_n > 0 && (a->category_labels || a->categories_n <= 20 || a->set_labels)) {
        exact_ticks(a, a->categories, a->set_labels ? a->set_labels : a->category_labels,
                    a->set_labels ? a->set_labels_n : a->categories_n, a->categories_n);
        if (!a->category_labels && !a->set_labels && !labels_fit(a, t, length, font, along)) auto_ticks(a, length, font, along);
    }
    else auto_ticks(a, length, font, along);

    // Ticks the script chose all stay, but labels that would overlap don't: names are slanted,
    // and numbers are thinned evenly.
    if (t->n > 1 && !labels_fit(a, t, length, font, along)) {
        bool names = a->set_labels || (a->categories_n > 0 && a->category_labels && !a->set_ticks && a->set_step == 0);
        if (names && along && length / t->n > font * 1.3) {
            t->slanted = true;
        } else {
            int every = 2;
            static const int skips[] = {2, 5, 10, 20, 50, 100, 200};
            for (int s = 0; s < 7; s++) {
                every = skips[s];
                double gap = length / (t->n - 1) * every, widest = 0;
                for (int i = 0; i < t->n; i++) widest = fmax(widest, text_width(t->label[i], font));
                if (gap >= (along ? widest + font * 0.9 : font * 2.0)) break;
            }
            // Keep the labels on round multiples of the step.
            double first = t->step > 0 ? floor(t->at[0] / t->step + 0.5) : 0;
            for (int i = 0; i < t->n; i++) if (fmod(fabs(first + i), every) != 0) t->label[i][0] = '\0';
        }
    }
    minor_ticks(a);
}

// ---------------------------------------------------------------------------
// Limits
// ---------------------------------------------------------------------------

static void data_limits(const Axis* a, double* lo, double* hi) {
    *lo = a->data_lo;
    *hi = a->data_hi;
    if (!(*lo <= *hi)) { *lo = a->log ? 1 : 0; *hi = a->log ? 10 : 1; }
    // Limits include the ticks the script asked for.
    for (int i = 0; i < a->set_ticks_n; i++) {
        if (a->log && a->set_ticks[i] <= 0) continue;
        *lo = fmin(*lo, a->set_ticks[i]);
        *hi = fmax(*hi, a->set_ticks[i]);
    }
    if (a->log && *lo <= 0) { *lo = *hi > 0 ? *hi / 1000 : 1; if (*hi <= 0) *hi = 10; }
    if (a->fixed_lo) *lo = a->set_lo;
    if (a->fixed_hi) *hi = a->set_hi;
    // Also catches a range too small for doubles to divide up.
    if (*hi - *lo <= fmax(fabs(*lo), fabs(*hi)) * 1e-12 || *hi - *lo < 1e-280) {
        double v = a->fixed_hi && !a->fixed_lo ? *hi : *lo;
        double half = fabs(v) < 1e-280 ? 1 : fabs(v) * 0.2;
        if (a->log) { if (!a->fixed_lo) *lo = v / 10; if (!a->fixed_hi || *hi <= *lo) *hi = v * 10; }
        else { if (!a->fixed_lo) *lo = v - half; if (!a->fixed_hi || *hi <= *lo) *hi = v + half; }
    }
}

void axis_layout(Axis* a, double length, double font, bool along) {
    double lo, hi;
    data_limits(a, &lo, &hi);
    length = fmax(length, 1);
    if (a->mode == LIMITS_PADDED) {
        double l = a->log ? log10(lo) : lo, h = a->log ? log10(hi) : hi, pad = (h - l) * 0.05;
        if (!a->fixed_lo && !a->sticky_lo) l -= pad;
        if (!a->fixed_hi && !a->sticky_hi) h += pad;
        lo = a->log ? pow(10, l) : l;
        hi = a->log ? pow(10, h) : h;
    }
    a->lo = lo;
    a->hi = hi;
    choose_ticks(a, length, font, along);
}

double axis_place(const Axis* a, double v) {
    double t;
    if (a->log) t = v > 0 ? (log10(v) - log10(a->lo)) / (log10(a->hi) - log10(a->lo)) : NAN;
    else t = (v - a->lo) / (a->hi - a->lo);
    return a->reversed ? 1 - t : t;
}

double axis_value(const Axis* a, double t) {
    if (a->reversed) t = 1 - t;
    if (a->log) return pow(10, log10(a->lo) + t * (log10(a->hi) - log10(a->lo)));
    return a->lo + t * (a->hi - a->lo);
}
