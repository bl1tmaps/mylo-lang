// A Dear ImGui window for figures, using the same raylib backend, style and scaling as Mylo IDE.

#include "mplot.h"

#include "ide_style.h"
#include "imgui.h"
#include "imgui_impl_raylib.hpp"
#include "raylib.h"
#include "ui_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

struct View {
    int fig = 0;
    Texture2D texture{};
    std::vector<unsigned char> rgb;
    int w = 0, h = 0;
    bool stale = true;
    float step[2] = {0, 0};   // 0 is automatic.
};

const char* const kColormaps[] = {"viridis", "plasma", "inferno", "turbo", "jet", "hot", "cool", "gray", "bone", "coolwarm", "hsv"};

std::string nameOf(const MplotApi& api, int fig) {
    std::string name = api.get_text(fig, "name", 0);
    return name.empty() ? "Figure " + std::to_string(fig) : name;
}

// Draws the figure again if it has changed, and sends it to the graphics card.
void refresh(const MplotApi& api, View& v, int w, int h) {
    if (w != v.w || h != v.h) v.stale = true;
    if (!v.stale) return;
    v.rgb.resize((size_t)w * h * 3);
    if (!api.render_rgb(v.fig, v.rgb.data(), w, h)) return;
    if (w != v.w || h != v.h || v.texture.id == 0) {
        if (v.texture.id != 0) UnloadTexture(v.texture);
        Image image = {v.rgb.data(), w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8};
        v.texture = LoadTextureFromImage(image);
        v.w = w;
        v.h = h;
    } else {
        UpdateTexture(v.texture, v.rgb.data());
    }
    v.stale = false;
}

void toolbar(const MplotApi& api, View& v, std::string& message) {
    auto key = [&](int k) {
        double state[MPLOT_STATE_COUNT] = {-1, -1, 0, 0, 0, (double)k};
        if (api.interact(v.fig, state, MPLOT_STATE_COUNT)) v.stale = true;
    };
    if (ImGui::Button("Home")) key(MPLOT_KEY_HOME);
    ImGui::SetItemTooltip("Back to the first view (R)");
    ImGui::SameLine();
    if (ImGui::Button("Grid")) key(MPLOT_KEY_GRID);
    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        std::string path = "figure" + std::to_string(v.fig) + ".png";
        message = api.save(v.fig, path.c_str()) ? "Saved " + path : "Couldn't save " + path;
    }
    ImGui::SetItemTooltip("Saves a PNG in the current folder (S)");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
    if (ImGui::BeginCombo("##map", "Colours")) {
        for (const char* map : kColormaps) {
            if (ImGui::Selectable(map) && api.set_text(v.fig, "colormap", map)) v.stale = true;
        }
        ImGui::EndCombo();
    }
    // Empty or 0 goes back to an automatic step.
    static const char* const names[] = {"x step", "y step"};
    static const char* const properties[] = {"xstep", "ystep"};
    for (int i = 0; i < 2; ++i) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 5);
        if (ImGui::InputFloat(names[i], &v.step[i], 0, 0, v.step[i] == 0 ? "auto" : "%g", ImGuiInputTextFlags_EnterReturnsTrue)) {
            v.step[i] = std::isfinite(v.step[i]) ? std::max(v.step[i], 0.0f) : 0.0f;
            double step = v.step[i];
            if (api.set(v.fig, properties[i], &step, 1)) v.stale = true;
        }
    }
    if (!message.empty()) {
        ImGui::SameLine();
        ImGui::TextUnformatted(message.c_str());
    }
}

int pressedKey() {
    if (ImGui::GetIO().WantTextInput) return MPLOT_KEY_NONE;
    static const struct { ImGuiKey key; int action; } keys[] = {
        {ImGuiKey_R, MPLOT_KEY_HOME}, {ImGuiKey_Home, MPLOT_KEY_HOME}, {ImGuiKey_G, MPLOT_KEY_GRID}, {ImGuiKey_Equal, MPLOT_KEY_IN},
        {ImGuiKey_KeypadAdd, MPLOT_KEY_IN}, {ImGuiKey_Minus, MPLOT_KEY_OUT}, {ImGuiKey_KeypadSubtract, MPLOT_KEY_OUT},
        {ImGuiKey_LeftArrow, MPLOT_KEY_LEFT}, {ImGuiKey_RightArrow, MPLOT_KEY_RIGHT}, {ImGuiKey_UpArrow, MPLOT_KEY_UP}, {ImGuiKey_DownArrow, MPLOT_KEY_DOWN},
    };
    for (const auto& k : keys) if (ImGui::IsKeyPressed(k.key)) return k.action;
    return MPLOT_KEY_NONE;
}

void figure(const MplotApi& api, View& v, std::string& message) {
    toolbar(api, v, message);
    ImVec2 room = ImGui::GetContentRegionAvail();
    int w = std::max(50, (int)room.x), h = std::max(50, (int)room.y);
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("plot", ImVec2((float)w, (float)h), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);

    const ImGuiIO& io = ImGui::GetIO();
    bool held = ImGui::IsItemActive();
    double state[MPLOT_STATE_COUNT] = {};
    state[MPLOT_MOUSE_X] = (io.MousePos.x - at.x) / w;
    state[MPLOT_MOUSE_Y] = (io.MousePos.y - at.y) / h;
    state[MPLOT_LEFT] = held && io.MouseDown[0];
    state[MPLOT_RIGHT] = held && io.MouseDown[1];
    state[MPLOT_WHEEL] = ImGui::IsItemHovered() ? io.MouseWheel : 0;
    state[MPLOT_KEY] = pressedKey();
    if (api.interact(v.fig, state, MPLOT_STATE_COUNT)) v.stale = true;
    if (!io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_S)) {
        std::string path = "figure" + std::to_string(v.fig) + ".png";
        message = api.save(v.fig, path.c_str()) ? "Saved " + path : "Couldn't save " + path;
    }

    refresh(api, v, w, h);
    ImGui::GetWindowDrawList()->AddImage((ImTextureID)(intptr_t)v.texture.id, at, ImVec2(at.x + w, at.y + h));
}

}  // namespace

// Shows one figure, or all of them if only is 0. Returns once the window is closed, or 0 if it can't be opened.
extern "C" MPLOT_EXPORT intptr_t mplot_imgui_show(intptr_t address, int only) {
    const MplotApi* api = reinterpret_cast<const MplotApi*>(address);
    if (!api || api->version != MPLOT_API_VERSION) return 0;
    std::vector<View> views;
    int width = 400, height = 300;
    for (int fig = api->next(0); fig; fig = api->next(fig)) {
        int w, h;
        if ((only != 0 && fig != only) || !api->size(fig, &w, &h)) continue;
        View v;
        v.fig = fig;
        views.push_back(v);
        width = std::max(width, w);
        height = std::max(height, h);
    }
    if (views.empty()) return 1;

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(width + 24, height + (views.size() > 1 ? 110 : 70), views.size() == 1 ? nameOf(*api, views[0].fig).c_str() : "Figures");
    if (!IsWindowReady()) return 0;
    SetTargetFPS(60);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui_ImplRaylib_Init();
    SetupImGuiStyle();
    ImGui::GetStyle().FramePadding = ImVec2(10.0f, 5.0f);
    {
        UiScaler scaler;
        std::string message;
        while (!WindowShouldClose()) {   // Escape closes it too.
            scaler.apply(0.0f, 16.0f);
            ImGui_ImplRaylib_NewFrame();
            ImGui::NewFrame();
            const ImGuiViewport* viewport = ImGui::GetMainViewport();
            ImGui::SetNextWindowPos(viewport->WorkPos);
            ImGui::SetNextWindowSize(viewport->WorkSize);
            ImGui::Begin("figures", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
            if (views.size() == 1) {
                figure(*api, views[0], message);
            } else if (ImGui::BeginTabBar("tabs")) {
                for (View& v : views) {
                    std::string tab = nameOf(*api, v.fig) + "###" + std::to_string(v.fig);
                    if (!ImGui::BeginTabItem(tab.c_str())) continue;
                    ImGui::PushID(v.fig);
                    figure(*api, v, message);
                    ImGui::PopID();
                    ImGui::EndTabItem();
                }
                ImGui::EndTabBar();
            }
            ImGui::End();
            ImGui::Render();
            BeginDrawing();
            ClearBackground(BACKGROUND_COLOR);
            ImGui_ImplRaylib_RenderDrawData(ImGui::GetDrawData());
            EndDrawing();
        }
    }
    for (View& v : views) if (v.texture.id != 0) UnloadTexture(v.texture);
    ImGui_ImplRaylib_Shutdown();
    ImGui::DestroyContext();
    CloseWindow();
    return 1;
}
