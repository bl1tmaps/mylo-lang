#include "plot_figure.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct { const char* name; Rgb color; } named[] = {
    {"r", {255, 0, 0}}, {"g", {0, 170, 0}}, {"b", {0, 0, 255}}, {"c", {0, 190, 190}}, {"m", {200, 0, 200}},
    {"y", {230, 190, 0}}, {"k", {0, 0, 0}}, {"w", {255, 255, 255}},
    {"red", {217, 38, 38}}, {"green", {46, 139, 60}}, {"blue", {0, 114, 189}}, {"cyan", {23, 190, 207}},
    {"magenta", {200, 30, 160}}, {"yellow", {237, 190, 32}}, {"black", {0, 0, 0}}, {"white", {255, 255, 255}},
    {"orange", {240, 130, 20}}, {"purple", {126, 47, 142}}, {"brown", {140, 86, 75}}, {"pink", {227, 119, 194}},
    {"gray", {127, 127, 127}}, {"grey", {127, 127, 127}}, {"navy", {20, 40, 110}}, {"teal", {0, 128, 128}},
    {"gold", {230, 170, 20}}, {"lightgray", {205, 205, 205}}, {"darkgray", {80, 80, 80}},
};

bool parse_color(const char* text, Rgb* out) {
    if (text[0] == '#') {
        if (strlen(text) != 7 || strspn(text + 1, "0123456789abcdefABCDEF") != 6) return false;
        unsigned v = (unsigned)strtoul(text + 1, NULL, 16);
        *out = (Rgb){(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v};
        return true;
    }
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) {
        if (strcmp(text, named[i].name) == 0) { *out = named[i].color; return true; }
    }
    return false;
}

bool parse_format(const char* s, Artist* a) {
    if (!s[0]) return true;
    if (parse_color(s, &a->color)) { a->has_color = true; return true; }
    bool line = false, marker = false;
    LineStyle style = LINE_NONE;
    char mark = 0;
    while (*s) {
        if (s[0] == '-' && s[1] == '-') { style = LINE_DASHED; line = true; s += 2; continue; }
        if (s[0] == '-' && s[1] == '.') { style = LINE_DASHDOT; line = true; s += 2; continue; }
        if (s[0] == '-') { style = LINE_SOLID; line = true; s++; continue; }
        if (s[0] == ':') { style = LINE_DOTTED; line = true; s++; continue; }
        if (strchr("o.x+*sd^v<>ph", *s)) { mark = *s++; marker = true; continue; }
        if (*s == '#') {
            char hex[8] = {0};
            strncpy(hex, s, 7);
            if (!parse_color(hex, &a->color)) return false;
            a->has_color = true;
            s += 7;
            continue;
        }
        char one[2] = {*s, 0};
        if (!parse_color(one, &a->color)) return false;
        a->has_color = true;
        s++;
    }
    // As in MATLAB, a marker without a line style means no line.
    if (marker) a->marker = mark;
    if (line || marker) a->style = style;
    return true;
}

Rgb series_color(int i) {
    static const Rgb order[] = {{0, 114, 189}, {217, 83, 25}, {237, 177, 32}, {126, 47, 142}, {119, 172, 48}, {77, 190, 238}, {162, 20, 47}};
    return order[i % 7];
}

Rgb mix(Rgb a, Rgb b, double t) {
    return (Rgb){(unsigned char)(a.r + (b.r - a.r) * t + 0.5), (unsigned char)(a.g + (b.g - a.g) * t + 0.5),
                 (unsigned char)(a.b + (b.b - a.b) * t + 0.5)};
}

// Evenly spaced colours to blend between.
static const struct { const char* name; int n; unsigned at[11]; } maps[] = {
    {"viridis", 10, {0x440154, 0x482878, 0x3e4989, 0x31688e, 0x26828e, 0x1f9e89, 0x35b779, 0x6ece58, 0xb5de2b, 0xfde725}},
    {"plasma", 10, {0x0d0887, 0x46039f, 0x7201a8, 0x9c179e, 0xbd3786, 0xd8576b, 0xed7953, 0xfb9f3a, 0xfdca26, 0xf0f921}},
    {"inferno", 10, {0x000004, 0x1b0c41, 0x4a0c6b, 0x781c6d, 0xa52c60, 0xcf4446, 0xed6925, 0xfb9b06, 0xf7d13d, 0xfcffa4}},
    {"turbo", 11, {0x30123b, 0x4458cb, 0x3e9bfe, 0x18d6cb, 0x46f884, 0xa2fc3c, 0xe1dd37, 0xfea632, 0xf05b12, 0xc22403, 0x7a0403}},
    {"jet", 9, {0x000080, 0x0000ff, 0x0080ff, 0x00ffff, 0x80ff80, 0xffff00, 0xff8000, 0xff0000, 0x800000}},
    {"hot", 4, {0x0b0000, 0xff0000, 0xffff00, 0xffffff}},
    {"cool", 2, {0x00ffff, 0xff00ff}},
    {"gray", 2, {0x000000, 0xffffff}},
    {"bone", 4, {0x000000, 0x38384e, 0x8ca6a6, 0xffffff}},
    {"coolwarm", 9, {0x3b4cc0, 0x6788ee, 0x9abbff, 0xc9d7f0, 0xdddddd, 0xf0cdbb, 0xf7a889, 0xe26952, 0xb40426}},
    {"hsv", 7, {0xff0000, 0xffff00, 0x00ff00, 0x00ffff, 0x0000ff, 0xff00ff, 0xff0000}},
};

int colormap_count(void) { return (int)(sizeof(maps) / sizeof(maps[0])); }
const char* colormap_name(int map) { return map >= 0 && map < colormap_count() ? maps[map].name : ""; }

int find_colormap(const char* name) {
    for (int i = 0; i < colormap_count(); i++) if (strcmp(maps[i].name, name) == 0) return i;
    return -1;
}

static Rgb from_hex(unsigned v) { return (Rgb){(unsigned char)(v >> 16), (unsigned char)(v >> 8), (unsigned char)v}; }

Rgb colormap_at(int map, double t) {
    t = isfinite(t) ? clamp(t, 0, 1) : 0;
    double at = t * (maps[map].n - 1);
    int i = (int)at;
    if (i >= maps[map].n - 1) return from_hex(maps[map].at[maps[map].n - 1]);
    return mix(from_hex(maps[map].at[i]), from_hex(maps[map].at[i + 1]), at - i);
}
