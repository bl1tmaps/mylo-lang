#ifndef PLOT_AXIS_H
#define PLOT_AXIS_H

// An axis: its limits, its scale, and where its ticks go.

#include <stdbool.h>

#define MAX_TICKS 200
#define TICK_LABEL 48
#define MAX_VALUE 1e300   // Anything larger is left off, so that arithmetic on limits can't overflow.

typedef enum { LIMITS_TICKS, LIMITS_TIGHT, LIMITS_PADDED } LimitMode;

typedef struct {
    int n;
    double at[MAX_TICKS];
    char label[MAX_TICKS][TICK_LABEL];   // Empty where a label wouldn't fit.
    double step;       // The spacing, or 0 when it isn't even.
    int minor_n;
    double minor[MAX_TICKS * 4];
    char note[TICK_LABEL];   // A factor or offset shared by every label, such as "×10³".
    bool slanted;      // The labels are too wide to sit side by side.
} Ticks;

typedef struct {
    // Set by the script.
    bool fixed_lo, fixed_hi;
    double set_lo, set_hi;
    LimitMode mode;
    bool log, reversed;
    double set_step;         // 0 to choose one.
    int set_count;           // About how many steps to aim for, or 0.
    int set_minor;           // Minor steps per major one, -1 to choose, 0 for none.
    double* set_ticks;       // Exact positions, or NULL.
    int set_ticks_n;
    char** set_labels;
    int set_labels_n;
    char format[TICK_LABEL]; // See format_value().
    bool hidden;             // No ticks or labels.

    // What the data needs.
    double data_lo, data_hi;
    bool whole;                  // Counts and cells, where a tick at 1.5 would mean nothing.
    bool sticky_lo, sticky_hi;   // Limits that end exactly at the data, as bars do at zero.
    double* categories;          // Tick positions from bars and boxes.
    char** category_labels;
    int categories_n;

    // Worked out by axis_layout().
    double lo, hi;
    Ticks ticks;
} Axis;

// Chooses limits and ticks for an axis this many pixels long. Labels are measured at font_size, and
// along is true if they're side by side, as on an x axis, rather than stacked.
void axis_layout(Axis* a, double length, double font_size, bool along);

// Where a value falls between the limits, 0 to 1, allowing for the scale and direction.
double axis_place(const Axis* a, double v);
double axis_value(const Axis* a, double t);

// The smallest "nice" step (1, 2, 2.5 or 5 times a power of ten) that covers range in at most this many.
double nice_step(double range, int most);
// Formats a tick: a printf format with one number in it, or "percent", "si", "comma" or "sci".
void format_value(char* out, int size, const char* format, double v);
bool format_valid(const char* format);

#endif
