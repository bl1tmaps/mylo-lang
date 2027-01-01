#pragma once

#include "imgui.h"

bool ImGui_ImplRaylib_Init();
void ImGui_ImplRaylib_Shutdown();
void ImGui_ImplRaylib_NewFrame();
void ImGui_ImplRaylib_RenderDrawData(ImDrawData* draw_data);

ImFont* ImGui_ImplRaylib_GetMonoFont();
ImFont* ImGui_ImplRaylib_GetUiFont();
// The size to push the mono font at for code: larger than the surrounding text, and in step with it.
inline float ImGui_ImplRaylib_GetMonoFontSize() { return ImGui::GetStyle().FontSizeBase * (28.0f / 18.0f); }
bool ImGui_ImplRaylib_LoadFonts(float fontSize = 16.0f);
