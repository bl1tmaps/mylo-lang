// MyloEdit: Mylo IDE's script editor on its own, without the debugger and its panels.
//
//   myloedit [script...]

#include "TextEditor.h"
#include "config_dir.hpp"
#include "ide_style.h"
#include "imgui.h"
#include "imgui_impl_raylib.hpp"
#include "mylo_lsp.hpp"
#include "raylib.h"
#include "ui_scale.hpp"

extern "C" {
#include "utils.h"
#include "version.h"
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

const double kDiagnosticsDelay = 0.3;   // Seconds after the last edit, so typing stays smooth.

void printUsage() {
    std::cout << "MyloEdit - Mylo Script Editor\n\n"
              << "Usage:\n"
              << "  myloedit [file...]    Open scripts, creating any that don't exist when saved\n"
              << "  myloedit --version    Show the build version\n"
              << "  myloedit --help       Show this help message\n";
}

bool readFile(const std::string& path, std::string& outText) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    outText.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

std::string withLineEnding(const std::string& text, bool crlf) {
    if (!crlf) return text;
    std::string out;
    out.reserve(text.size() + text.size() / 32);
    for (char c : text) {
        if (c == '\n') out += '\r';
        out += c;
    }
    return out;
}

struct Document {
    int id = 0;
    std::string path;       // Empty until an untitled document is saved.
    std::unique_ptr<TextEditor> editor;
    std::string savedText;
    bool crlf = false;
    bool modified = false;
    bool diagnosticsDue = true;
    double lastEditTime = 0.0;

    std::string name() const { return path.empty() ? "untitled" : fs::path(path).filename().string(); }
};

class MyloEditApp {
public:
    explicit MyloEditApp(const std::string& configDir) : m_configDir(configDir) {
        loadSettings();
        m_scaler.apply(m_uiScale, m_textSize);
    }

    void openDocument(const std::string& rawPath) {
        std::error_code ec;
        std::string path = fs::absolute(rawPath, ec).lexically_normal().string();
        if (ec) path = rawPath;

        for (const auto& doc : m_documents) {
            if (doc->path == path) {
                m_selectDocumentId = doc->id;
                return;
            }
        }

        if (fs::is_directory(path, ec)) {
            m_status = "'" + path + "' is a folder, not a script";
            return;
        }

        std::string text;
        bool exists = fs::exists(path, ec);
        if (exists && !readFile(path, text)) {
            m_status = "Could not read '" + path + "'";
            return;
        }

        Document& doc = addDocument(path);
        doc.crlf = text.find("\r\n") != std::string::npos;
        doc.editor->SetText(text);
        doc.savedText = doc.editor->GetText();
        m_status = exists ? "Opened " + doc.name() : doc.name() + " is new, and is created when saved";
    }

    void newDocument() { addDocument(""); }

    bool isEmpty() const { return m_documents.empty(); }
    bool isDone() const { return m_done; }

    void requestQuit() {
        m_quitting = true;
        continueQuit();
    }

    void update() {
        m_scaler.apply(m_uiScale, m_textSize);

        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::Begin("##MyloEdit", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_MenuBar |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar(2);

        renderMenuBar();
        handleShortcuts();
        renderTabs();
        renderStatusBar();
        renderPathPopup();
        renderUnsavedPopup();

        ImGui::End();

        updateDiagnostics();
        updateWindowTitle();
    }

    // Writes nothing until a setting is changed from what was loaded.
    void saveSettings() {
        if (m_uiScale == m_savedUiScale && m_textSize == m_savedTextSize) return;
        std::error_code ec;
        fs::create_directories(m_configDir, ec);
        std::ofstream out(settingsPath(), std::ios::trunc);
        out << "font_size=" << m_textSize << "\n";
        out << "ui_scale=" << m_uiScale << "\n";
        m_savedUiScale = m_uiScale;
        m_savedTextSize = m_textSize;
    }

private:
    enum class PathAction { None, Open, SaveAs };

    fs::path settingsPath() const { return fs::path(m_configDir) / "settings.ini"; }

    void loadSettings() {
        std::ifstream in(settingsPath());
        std::string line;
        while (std::getline(in, line)) {
            size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string key = line.substr(0, eq);
            float value = (float)std::atof(line.c_str() + eq + 1);
            if (key == "font_size") m_textSize = clampTextSize(value);
            else if (key == "ui_scale") m_uiScale = clampUiScale(value);
        }
        m_savedUiScale = m_uiScale;
        m_savedTextSize = m_textSize;
    }

    Document& addDocument(const std::string& path) {
        auto doc = std::make_unique<Document>();
        doc->id = m_nextDocumentId++;
        doc->path = path;
        doc->editor = std::make_unique<TextEditor>();
        doc->editor->SetLanguageDefinition(TextEditor::LanguageDefinition::Mylo());
        m_selectDocumentId = doc->id;
        m_documents.push_back(std::move(doc));
        return *m_documents.back();
    }

    Document* findDocument(int id) {
        for (auto& doc : m_documents) {
            if (doc->id == id) return doc.get();
        }
        return nullptr;
    }

    Document* activeDocument() { return findDocument(m_activeDocumentId); }

    bool save(Document& doc) {
        if (doc.path.empty()) {
            beginPathPopup(PathAction::SaveAs, doc.id);
            return false;
        }

        std::string text = doc.editor->GetText();
        std::string onDisk = withLineEnding(text, doc.crlf);
        std::ofstream out(doc.path, std::ios::binary | std::ios::trunc);
        out.write(onDisk.data(), (std::streamsize)onDisk.size());
        out.close();
        if (!out) {
            m_status = "Could not save '" + doc.path + "'";
            return false;
        }

        doc.savedText = text;
        doc.modified = false;
        m_status = "Saved " + doc.name();
        return true;
    }

    void removeDocument(int id) {
        m_documents.erase(std::remove_if(m_documents.begin(), m_documents.end(),
                                         [&](const std::unique_ptr<Document>& doc) { return doc->id == id; }),
                          m_documents.end());
        if (m_analyzedDocumentId == id) m_analyzedDocumentId = -1;
        if (m_documents.empty() && !m_quitting) newDocument();
    }

    void requestClose(int id) {
        Document* doc = findDocument(id);
        if (!doc) return;
        if (doc->modified) {
            m_unsavedDocumentId = id;
            m_openUnsavedPopup = true;
        } else {
            removeDocument(id);
        }
    }

    void continueQuit() {
        for (auto& doc : m_documents) {
            if (doc->modified) {
                m_selectDocumentId = doc->id;
                m_unsavedDocumentId = doc->id;
                m_openUnsavedPopup = true;
                return;
            }
        }
        m_done = true;
    }

    // Once a document's unsaved changes are dealt with, carry on with whatever needed that.
    void finishUnsaved(int id) {
        m_unsavedDocumentId = -1;
        if (m_quitting) {
            continueQuit();
        } else {
            removeDocument(id);
        }
    }

    void beginPathPopup(PathAction action, int documentId) {
        m_pathAction = action;
        m_pathDocumentId = documentId;
        m_openPathPopup = true;
        Document* doc = findDocument(documentId);
        std::string initial = doc ? doc->path : "";
        std::strncpy(m_pathBuffer, initial.c_str(), sizeof(m_pathBuffer) - 1);
        m_pathBuffer[sizeof(m_pathBuffer) - 1] = '\0';
    }

    void renderMenuBar() {
        if (!ImGui::BeginMenuBar()) return;
        if (ImGui::BeginMenu("File")) {
            Document* doc = activeDocument();
            if (ImGui::MenuItem("New", "Ctrl+N")) newDocument();
            if (ImGui::MenuItem("Open...", "Ctrl+O")) beginPathPopup(PathAction::Open, -1);
            ImGui::Separator();
            if (ImGui::MenuItem("Save", "Ctrl+S", false, doc != nullptr)) save(*doc);
            if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S", false, doc != nullptr)) beginPathPopup(PathAction::SaveAs, doc->id);
            ImGui::Separator();
            if (ImGui::MenuItem("Close Tab", "Ctrl+W", false, doc != nullptr)) requestClose(doc->id);
            if (ImGui::MenuItem("Exit")) requestQuit();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("Larger Text", "Ctrl+=")) m_textSize = clampTextSize(m_textSize + 1.0f);
            if (ImGui::MenuItem("Smaller Text", "Ctrl+-")) m_textSize = clampTextSize(m_textSize - 1.0f);
            if (ImGui::MenuItem("Reset Text Size")) m_textSize = kDefaultTextSize;
            ImGui::Separator();
            if (ImGui::BeginMenu("Interface Scale")) {
                for (float scale : kUiScales) {
                    if (ImGui::MenuItem(uiScaleLabel(scale).c_str(), nullptr, m_uiScale == scale)) m_uiScale = scale;
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }

    void handleShortcuts() {
        if (ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) return;

        const ImGuiIO& io = ImGui::GetIO();
        if (!io.KeyCtrl || io.KeyAlt) return;

        Document* doc = activeDocument();
        if (ImGui::IsKeyPressed(ImGuiKey_N, false)) newDocument();
        else if (ImGui::IsKeyPressed(ImGuiKey_O, false)) beginPathPopup(PathAction::Open, -1);
        else if (doc && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            if (io.KeyShift) beginPathPopup(PathAction::SaveAs, doc->id);
            else save(*doc);
        }
        else if (doc && ImGui::IsKeyPressed(ImGuiKey_W, false)) requestClose(doc->id);
        else m_textSize = clampTextSize(m_textSize + textSizeShortcut());
    }

    void renderTabs() {
        const float statusHeight = ImGui::GetFrameHeightWithSpacing();

        if (!ImGui::BeginTabBar("##Documents", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_AutoSelectNewTabs)) return;

        int closeId = -1;
        for (auto& doc : m_documents) {
            std::string label = doc->name() + "###doc" + std::to_string(doc->id);
            ImGuiTabItemFlags flags = doc->modified ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
            if (m_selectDocumentId == doc->id) flags |= ImGuiTabItemFlags_SetSelected;

            bool open = true;
            if (ImGui::BeginTabItem(label.c_str(), &open, flags)) {
                m_activeDocumentId = doc->id;

                ImVec2 size = ImGui::GetContentRegionAvail();
                size.y -= statusHeight;

                doc->editor->Render("##Editor", size, false);
                // Clicking beside a line number sets a breakpoint, but there's no debugger here to use it.
                if (doc->editor->ConsumeBreakpointsChanged()) doc->editor->SetBreakpoints({});
                if (doc->editor->IsTextChanged()) {
                    doc->modified = doc->editor->GetText() != doc->savedText;
                    doc->diagnosticsDue = true;
                    doc->lastEditTime = ImGui::GetTime();
                }
                ImGui::EndTabItem();
            }
            if (!open) closeId = doc->id;
        }
        m_selectDocumentId = -1;
        ImGui::EndTabBar();

        if (closeId != -1) requestClose(closeId);
    }

    void renderStatusBar() {
        Document* doc = activeDocument();
        if (!doc) return;

        auto cursor = doc->editor->GetCursorPosition();
        ImGui::Text("Ln %d, Col %d | %s |", cursor.mLine + 1, cursor.mColumn + 1, doc->crlf ? "CRLF" : "LF");
        ImGui::SameLine();

        // The path goes last, so a long one can't push the message out of the window.
        const auto& diagnostics = MyloLspProvider::instance().getDiagnostics();
        if (m_analyzedDocumentId == doc->id && !diagnostics.empty()) {
            const auto& first = diagnostics[0];
            std::string where = first.file.empty() ? "Line " : fs::path(first.file).filename().string() + " line ";
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s%d: %s |", where.c_str(), first.line, first.message.c_str());
        } else if (!m_status.empty()) {
            ImGui::Text("%s |", m_status.c_str());
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", doc->path.empty() ? "untitled" : doc->path.c_str());
    }

    void renderPathPopup() {
        if (m_openPathPopup) {
            ImGui::OpenPopup("Script Path");
            m_openPathPopup = false;
            m_focusPathInput = true;
        }

        if (!ImGui::BeginPopupModal("Script Path", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

        if (m_focusPathInput) {
            ImGui::SetKeyboardFocusHere();
            m_focusPathInput = false;
        }
        ImGui::SetNextItemWidth(std::min(ImGui::GetFontSize() * 36.0f, ImGui::GetMainViewport()->Size.x * 0.9f));
        bool confirmed = ImGui::InputText("##Path", m_pathBuffer, sizeof(m_pathBuffer), ImGuiInputTextFlags_EnterReturnsTrue);
        confirmed |= ImGui::Button(m_pathAction == PathAction::Open ? "Open" : "Save");
        ImGui::SameLine();
        bool cancelled = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false);

        if (confirmed && m_pathBuffer[0] != '\0') {
            ImGui::CloseCurrentPopup();
            if (m_pathAction == PathAction::Open) {
                openDocument(m_pathBuffer);
            } else if (Document* doc = findDocument(m_pathDocumentId)) {
                std::error_code ec;
                std::string path = fs::absolute(m_pathBuffer, ec).lexically_normal().string();
                doc->path = ec ? std::string(m_pathBuffer) : path;
                if (save(*doc) && m_unsavedDocumentId == doc->id) finishUnsaved(doc->id);
            }
        } else if (cancelled) {
            ImGui::CloseCurrentPopup();
            m_unsavedDocumentId = -1;
            m_quitting = false;
        }
        ImGui::EndPopup();
    }

    void renderUnsavedPopup() {
        if (m_openUnsavedPopup) {
            ImGui::OpenPopup("Unsaved Changes");
            m_openUnsavedPopup = false;
        }

        if (!ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;

        Document* doc = findDocument(m_unsavedDocumentId);
        ImGui::Text("Save changes to %s?", doc ? doc->name().c_str() : "this script");

        if (ImGui::Button("Save") && doc) {
            ImGui::CloseCurrentPopup();
            if (save(*doc)) finishUnsaved(doc->id);
        }
        ImGui::SameLine();
        if (ImGui::Button("Don't Save") && doc) {
            ImGui::CloseCurrentPopup();
            doc->modified = false;
            finishUnsaved(doc->id);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
            m_unsavedDocumentId = -1;
            m_quitting = false;
        }
        ImGui::EndPopup();
    }

    void updateDiagnostics() {
        Document* doc = activeDocument();
        if (!doc) return;

        // Completions come from whichever document was analysed last.
        bool switched = m_analyzedDocumentId != doc->id;
        bool settled = doc->diagnosticsDue && ImGui::GetTime() - doc->lastEditTime >= kDiagnosticsDelay;
        if (!switched && !settled) return;

        auto& lsp = MyloLspProvider::instance();
        lsp.analyzeDocument(doc->editor->GetText(), doc->editor->GetCursorPosition().mLine, doc->path);

        TextEditor::ErrorMarkers markers;
        for (const auto& diagnostic : lsp.getDiagnostics()) {
            // An error in an imported file has that file's line number, so it isn't marked here.
            if (diagnostic.file.empty()) markers[diagnostic.line] = diagnostic.message;
        }
        doc->editor->SetErrorMarkers(markers);

        doc->diagnosticsDue = false;
        m_analyzedDocumentId = doc->id;
    }

    void updateWindowTitle() {
        Document* doc = activeDocument();
        std::string title = "MyloEdit";
        if (doc) title += " - " + doc->name() + (doc->modified ? " *" : "");
        if (title != m_windowTitle) {
            m_windowTitle = title;
            SetWindowTitle(title.c_str());
        }
    }

    std::vector<std::unique_ptr<Document>> m_documents;
    int m_nextDocumentId = 1;
    int m_activeDocumentId = -1;
    int m_selectDocumentId = -1;
    int m_analyzedDocumentId = -1;

    int m_unsavedDocumentId = -1;
    bool m_openUnsavedPopup = false;
    bool m_quitting = false;
    bool m_done = false;

    PathAction m_pathAction = PathAction::None;
    int m_pathDocumentId = -1;
    bool m_openPathPopup = false;
    bool m_focusPathInput = false;
    char m_pathBuffer[1024] = {};

    std::string m_configDir;
    UiScaler m_scaler;
    float m_uiScale = 0.0f;   // 1 is 100%; 0 follows the display's scale
    float m_textSize = kDefaultTextSize;
    float m_savedUiScale = 0.0f;
    float m_savedTextSize = kDefaultTextSize;

    std::string m_status;
    std::string m_windowTitle;
};

} // namespace

int main(int argc, char** argv) {
    std::vector<std::string> paths;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            printUsage();
            return 0;
        }
        if (arg == "-v" || arg == "--version") {
            std::cout << "MyloEdit " << MYLO_VERSION_FULL << "\n";
            return 0;
        }
        if (arg.rfind("-", 0) == 0) {
            std::cerr << "Unknown option: " << arg << "\n\n";
            printUsage();
            return 1;
        }
        paths.push_back(arg);
    }

    SetTraceLogLevel(LOG_WARNING);
    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(1100, 720, "MyloEdit");
    if (!IsWindowReady()) {
        std::cerr << "Error: Failed to initialize Raylib window." << std::endl;
        return 1;
    }
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;   // A script editor has no layout worth a stray .ini file.

    ImGui::StyleColorsDark();
    ImGui_ImplRaylib_Init();
    SetupImGuiStyle();

    // Imports are also looked for beside mylo, which is built and packaged next to this program.
    std::snprintf(mylo_exe_dir, sizeof(mylo_exe_dir), "%s", fs::path(GetApplicationDirectory()).parent_path().string().c_str());

    {
        MyloEditApp app(configDirectory("MyloEdit", "myloedit", "MYLOEDIT_CONFIG"));
        for (const auto& path : paths) app.openDocument(path);
        if (app.isEmpty()) app.newDocument();

        while (!app.isDone()) {
            if (WindowShouldClose()) app.requestQuit();

            if (IsFileDropped()) {
                FilePathList dropped = LoadDroppedFiles();
                for (unsigned int i = 0; i < dropped.count; ++i) app.openDocument(dropped.paths[i]);
                UnloadDroppedFiles(dropped);
            }

            ImGui_ImplRaylib_NewFrame();
            ImGui::NewFrame();

            app.update();

            ImGui::Render();

            BeginDrawing();
            ClearBackground(BACKGROUND_COLOR);
            ImGui_ImplRaylib_RenderDrawData(ImGui::GetDrawData());
            EndDrawing();
        }
        app.saveSettings();
    }

    ImGui_ImplRaylib_Shutdown();
    ImGui::DestroyContext();
    CloseWindow();
    return 0;
}
