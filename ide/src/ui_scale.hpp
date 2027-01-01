#pragma once

// The interface scale and text size, shared by Mylo IDE and MyloEdit.

#include "imgui.h"
#include "raylib.h"

#include <algorithm>
#include <string>

inline constexpr float kMinUiScale = 1.0f;
inline constexpr float kMaxUiScale = 3.0f;
inline constexpr float kUiScales[] = {0.0f, 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.5f, 3.0f};   // 0 is automatic
inline constexpr float kMinTextSize = 10.0f;
inline constexpr float kMaxTextSize = 40.0f;
inline constexpr float kDefaultTextSize = 18.0f;

inline float clampTextSize(float size) { return std::clamp(size, kMinTextSize, kMaxTextSize); }

// A scale read from a settings file: in range, or 0 for automatic.
inline float clampUiScale(float scale) { return scale > 0.0f ? std::clamp(scale, kMinUiScale, kMaxUiScale) : 0.0f; }

// The display's scale, such as 2 for 200%.
inline float displayScale() {
#ifdef __APPLE__
    return 1.0f;   // macOS scales windows itself.
#else
    return std::clamp(GetWindowScaleDPI().x, kMinUiScale, kMaxUiScale);
#endif
}

inline std::string uiScaleLabel(float scale) {
    std::string percent = std::to_string((int)((scale > 0.0f ? scale : displayScale()) * 100.0f + 0.5f)) + "%";
    return scale > 0.0f ? percent : "Automatic (" + percent + ")";
}

// How far Ctrl+= and Ctrl+- (or their keypad keys) change the text size this frame. They repeat while held.
inline float textSizeShortcut() {
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.KeyCtrl || io.KeyAlt) return 0.0f;
    if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) return 1.0f;
    if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) return -1.0f;
    return 0.0f;
}

// Resizes the window about its centre, as far as the screen allows.
inline void resizeWindow(float factor) {
    if (factor == 1.0f || IsWindowMaximized() || IsWindowFullscreen()) return;
    int monitor = GetCurrentMonitor();
    Vector2 screen = GetMonitorPosition(monitor), pos = GetWindowPosition();
    int screenW = GetMonitorWidth(monitor), screenH = GetMonitorHeight(monitor);
    int oldW = GetScreenWidth(), oldH = GetScreenHeight();
    // Room is left for the title bar and any panels on the desktop.
    int w = std::min((int)(oldW * factor), std::max(oldW, screenW * 9 / 10));
    int h = std::min((int)(oldH * factor), std::max(oldH, screenH * 17 / 20));
    int x = std::clamp((int)(pos.x - screen.x) + (oldW - w) / 2, 0, std::max(0, screenW - w));
    int y = std::clamp((int)(pos.y - screen.y) + (oldH - h) / 2, 0, std::max(0, screenH - h));
    SetWindowSize(w, h);
    SetWindowPosition((int)screen.x + x, (int)screen.y + y);
}

// Applies the scale and text size to ImGui's style and the window. Create it once the style is
// set up, as it keeps that style as the one for 100%.
class UiScaler {
public:
    // uiScale is a setting from kUiScales. Call it once per frame, outside any window.
    void apply(float uiScale, float textSize) {
        ImGuiStyle& style = ImGui::GetStyle();
        float scale = uiScale > 0.0f ? uiScale : displayScale();
        if (scale != m_scale) {
            // Always scaled from the original, as ScaleAllSizes() rounds.
            style = m_baseStyle;
            style.ScaleAllSizes(scale);
            style.FontScaleMain = scale;
            resizeWindow(scale / m_scale);
            m_scale = scale;
            m_textSize = 0.0f;
        }
        if (textSize != m_textSize) {
            // During a frame ImGui puts FontSizeBase back whenever a font is popped, so a change
            // has to wait for the next one.
            style._NextFrameFontSizeBase = textSize;
            m_textSize = textSize;
        }
    }

    float scale() const { return m_scale; }

private:
    ImGuiStyle m_baseStyle = ImGui::GetStyle();
    float m_scale = 1.0f;
    float m_textSize = 0.0f;
};
