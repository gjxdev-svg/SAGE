#include "HubApp.h"

#include "SdlRenderer.h"
#include "UI/EditorProject.h"

#include "imgui_internal.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

#ifndef SAGE_HUB_ASSET_DIR
#define SAGE_HUB_ASSET_DIR ""
#endif
#ifndef SAGE_EDITOR_ICON_DIR
#define SAGE_EDITOR_ICON_DIR ""
#endif

namespace Hub {

using namespace UI;
namespace fs = std::filesystem;

namespace {

ImVec2 operator+(ImVec2 a, ImVec2 b) { return ImVec2(a.x + b.x, a.y + b.y); }

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool Contains(const std::string& hay, const char* needle) {
    if (!needle || !*needle) return true;
    return Lower(hay).find(Lower(needle)) != std::string::npos;
}

void CopyTo(char* dst, size_t cap, const std::string& s) {
    std::snprintf(dst, cap, "%s", s.c_str());
}

// Draws wrapped text and returns its height in pixels.
float DrawWrapped(ImFont* font, float dp, ImVec2 pos, ImU32 col, const std::string& text, float wrapPx) {
    ImGui::GetWindowDrawList()->AddText(font, S(dp), pos, col, text.c_str(), nullptr, wrapPx);
    return font->CalcTextSizeA(S(dp), FLT_MAX, wrapPx, text.c_str()).y;
}

float WrappedHeight(ImFont* font, float dp, const std::string& text, float wrapPx) {
    return font->CalcTextSizeA(S(dp), FLT_MAX, wrapPx, text.c_str()).y;
}

const char* const kPlatforms[] = { "macOS", "Windows", "Linux" };

std::string PlatformOf(const ProjectRow& r) { return r.platform.empty() ? HostPlatformName() : r.platform; }

bool HasValue(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

void Toggle(std::vector<std::string>& v, const std::string& s) {
    auto it = std::find(v.begin(), v.end(), s);
    if (it == v.end()) v.push_back(s); else v.erase(it);
}

std::string FilterLabel(const char* what, const std::vector<std::string>& v) {
    if (v.empty()) return what;
    if (v.size() == 1) return std::string(what) + ": " + v[0];
    return std::string(what) + " (" + std::to_string(v.size()) + ")";
}

std::string FileManagerName() {
#if defined(__APPLE__)
    return "Show in Finder";
#elif defined(_WIN32)
    return "Show in Explorer";
#else
    return "Show in file manager";
#endif
}

std::string VersionLabel(const EditorInstall* e) {
    if (!e) return "No editor";
    return e->version.empty() ? "Unknown" : e->version;
}

std::string InstallTitle(const EditorInstall& e) {
    return e.version.empty() ? "SAGE Editor" : "SAGE " + e.version;
}

// Draws a search box that ends at rightX. Returns the x it starts at.
float DrawSearch(const char* id, char* buf, size_t cap, float rightX, float y, float w, float h) {
    TextField(id, buf, cap, ImVec2(rightX - w, y), ImVec2(w, h), "Search", Icon::Search, true);
    return rightX - w;
}

} // namespace

// =====================================================================================================================
//  setup
// =====================================================================================================================
bool HubApp::Init(SDL_Window* window, SDL_Renderer* renderer) {
    m_window = window;
    m_renderer = renderer;

    // logo: Hub/Assets/logo.png wins, the editor icon is the stand-in until there is one
    std::vector<std::string> candidates;
    if (const char* base = SDL_GetBasePath()) {
        candidates.push_back(std::string(base) + "Assets/Hub/logo.png");
        candidates.push_back(std::string(base) + "Assets/Hub/sage_icon_256.png");
    }
    candidates.push_back(std::string(SAGE_HUB_ASSET_DIR) + "/logo.png");
    candidates.push_back(std::string(SAGE_EDITOR_ICON_DIR) + "/sage_icon_256.png");
    for (const std::string& c : candidates) {
        m_logo = HubGfx::LoadTexture(m_renderer, c.c_str(), &m_logoW, &m_logoH);
        if (m_logo) break;
    }

    std::vector<std::string> editorIcons;
    if (const char* base = SDL_GetBasePath()) editorIcons.push_back(std::string(base) + "Assets/Hub/sage_icon_256.png");
    editorIcons.push_back(std::string(SAGE_EDITOR_ICON_DIR) + "/sage_icon_256.png");
    for (const std::string& c : editorIcons) {
        m_editorLogo = HubGfx::LoadTexture(m_renderer, c.c_str(), &m_editorLogoW, &m_editorLogoH);
        if (m_editorLogo) break;
    }

    m_store.Load();
    m_store.DetectInstalls();
    m_store.RefreshProjects();

    m_page = SetupVisible() ? Page::Setup : Page::Projects;
    m_bannerSince = 0;
    return true;
}

void HubApp::Shutdown() {
    m_store.Save();
    if (m_logo) { SDL_DestroyTexture(m_logo); m_logo = nullptr; }
    if (m_editorLogo) { SDL_DestroyTexture(m_editorLogo); m_editorLogo = nullptr; }
}

bool HubApp::SetupVisible() const {
    return !m_store.settings.setupDone && m_store.projects.empty();
}

void HubApp::ShowPage(const std::string& name) {
    if (name == "setup") Go(Page::Setup);
    else if (name == "projects") Go(Page::Projects);
    else if (name == "templates") Go(Page::Templates);
    else if (name == "installs") Go(Page::Installs);
    else if (name == "new") { BeginNewProject(); Go(Page::NewProject); }
    else if (name == "install-dialog") { Go(Page::Installs); OpenModal(Modal::InstallEditor); }
    else if (name == "prefs") { OpenModal(Modal::Preferences); }
    else if (name == "edit-name" || name == "edit-args" || name == "edit-tags") {
        Go(Page::Projects);
        if (m_store.projects.empty()) return;
        const ProjectRow& r = m_store.projects.front();
        m_editProject = r.path;
        if (name == "edit-tags") { m_editTags = r.tags; OpenModal(Modal::Tags); }
        else { m_editKind = name == "edit-name" ? EditKind::DisplayName : EditKind::CommandLine; CopyTo(m_editBuf, sizeof(m_editBuf), name == "edit-name" ? r.name : r.commandLine); OpenModal(Modal::TextEdit); }
    }
}

void HubApp::Go(Page page) {
    m_page = page;
    m_store.RefreshProjects();
}

void HubApp::Notify(const std::string& text, bool error) {
    m_toasts.push_back({ text, error, m_time + (error ? 6.0 : 3.5) });
}

void HubApp::ShowMessage(const std::string& title, const std::string& text) {
    m_msgTitle = title;
    m_msgText = text;
    OpenModal(Modal::Message);
}

void HubApp::Confirm(const std::string& title, const std::string& text, const std::string& okLabel, std::function<void()> onOk) {
    m_msgTitle = title;
    m_msgText = text;
    m_confirmOk = okLabel;
    m_confirmAction = std::move(onOk);
    OpenModal(Modal::Confirm);
}

void HubApp::OpenModal(Modal m) {
    m_modal = m;
    m_modalJustOpened = true;
}

// =====================================================================================================================
//  actions
// =====================================================================================================================
void HubApp::OpenProject(const std::string& path) {
    std::string error;
    std::string name = fs::path(::Sage::PathFromUtf8(path)).filename().string();
    for (const ProjectRow& p : m_store.projects) if (p.path == path) name = p.name;
    if (!m_store.Launch(path, &error)) {
        ShowMessage("Cannot open project", error);
        return;
    }
    Notify("Opening " + name + " in the SAGE Editor");
    if (m_store.settings.quitOnLaunch) m_quitAt = m_time + 1.0;
}

std::string HubApp::UniqueProjectName(const std::string& base, const std::string& parent) const {
    std::error_code ec;
    for (int n = 1; n < 1000; ++n) {
        const std::string name = n == 1 ? base : base + " " + std::to_string(n);
        if (!fs::exists(::Sage::PathFromUtf8(parent) / ::Sage::PathFromUtf8(name), ec)) return name;
    }
    return base;
}

void HubApp::BeginNewProject(int templateIndex) {
    m_templates = m_store.Templates();
    m_selectedTemplate = std::clamp(templateIndex, 0, int(m_templates.size()) - 1);
    m_templateFilterBuf[0] = 0;
    m_templateKindFilter = 0;
    const std::string location = m_store.ProjectsFolder();
    CopyTo(m_newLocation, sizeof(m_newLocation), location);
    CopyTo(m_newName, sizeof(m_newName), UniqueProjectName("My Game", location));
    m_newEditor = m_store.DefaultInstall() ? m_store.DefaultInstall()->path : "";
    m_newError.clear();
    m_newNameTouched = false;
    m_backPage = m_page == Page::NewProject ? Page::Projects : m_page;
}

void HubApp::StartNewProject(const Template& tmpl, const std::string& location, const std::string& name) {
    std::string root, error;
    if (!m_store.CreateProject(tmpl, location, name, &root, &error)) { m_newError = error; return; }

    m_store.settings.setupDone = true;
    m_store.Save();
    // the chosen editor becomes this project's editor
    if (!m_newEditor.empty()) m_store.SetProjectEditor(root, m_newEditor);
    Go(Page::Projects);
    OpenProject(root);
}

void HubApp::LocateEditor() {
    std::string start;
    if (const EditorInstall* e = m_store.DefaultInstall()) start = ::Sage::PathToUtf8(fs::path(::Sage::PathFromUtf8(e->path)).parent_path());
    m_pickLocate.ShowFile(m_window, start);
}

void HubApp::PollPickers() {
    std::string path, error;
    if (m_pickAddProject.Take(path)) {
        if (m_store.AddProject(path, &error)) {
            m_store.settings.setupDone = true;
            m_store.Save();
            Notify("Project added");
        } else ShowMessage("Cannot add project", error);
    }
    if (m_pickLocate.Take(path)) {
        const size_t before = m_store.installs.size();
        if (m_store.AddInstall(path, &error)) Notify(m_store.installs.size() > before ? "SAGE Editor added to Installs" : "That editor is already in Installs");
        else ShowMessage("Cannot add editor", error);
    }
    if (m_pickNewLocation.Take(path)) {
        CopyTo(m_newLocation, sizeof(m_newLocation), path);
        if (!m_newNameTouched) CopyTo(m_newName, sizeof(m_newName), UniqueProjectName("My Game", path));
        m_newError.clear();
    }
    if (m_pickPrefsFolder.Take(path)) {
        m_store.settings.projectsFolder = path;
        m_store.Save();
        CopyTo(m_prefsFolder, sizeof(m_prefsFolder), path);
    }
}

// =====================================================================================================================
//  frame
// =====================================================================================================================
std::vector<HubApp::Banner> HubApp::Banners() const {
    std::vector<Banner> list;
    list.push_back({ "SAGE " + LatestVersion() + " is a pre-release.", "Expect missing features and changes that can break projects between builds.", "" });
    if (m_store.installs.empty())
        list.push_back({ "No SAGE Editor found.", "Locate the editor you built to open your projects.", "Locate" });
    return list;
}

void HubApp::Frame() {
    m_time = ImGui::GetTime();
    PollPickers();
    if (m_quitAt > 0 && m_time >= m_quitAt) m_quit = true;
    if (m_page == Page::Setup && !SetupVisible()) m_page = Page::Projects;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##hub", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();

    const float W = vp->Size.x, H = vp->Size.y;
    DrawTopBar(W);

    float y = S(44);
    const bool banner = !m_bannersHidden;
    if (banner) { DrawBanner(y, W); y += S(48); }

    // sidebar
    const float margin = S(12);
    const bool collapsed = m_store.settings.sidebarCollapsed;
    const float sideW = collapsed ? S(52) : S(152);
    const float contentTop = y + S(8);
    DrawSidebar(ImVec2(margin, contentTop));

    // main panel
    const ImVec2 panelMin(margin + sideW + margin, contentTop);
    const ImVec2 panelMax(W - margin, H - margin);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(panelMin, panelMax, Col::Panel, S(12));
    dl->AddRect(ImVec2(panelMin.x + 0.5f, panelMin.y + 0.5f), ImVec2(panelMax.x - 0.5f, panelMax.y - 0.5f), Col::Border, S(12), 0, 1.0f);

    // pages draw into a clipped region so nothing leaks over the rounded corners
    dl->PushClipRect(panelMin, panelMax, true);
    const ImVec2 size(panelMax.x - panelMin.x, panelMax.y - panelMin.y);
    switch (m_page) {
    case Page::Setup:      PageSetup(panelMin, size); break;
    case Page::Projects:   PageProjects(panelMin, size); break;
    case Page::Templates:  PageTemplates(panelMin, size); break;
    case Page::Installs:   PageInstalls(panelMin, size); break;
    case Page::NewProject: PageNewProject(panelMin, size); break;
    }
    dl->PopClipRect();

    DrawToasts(W, H);
    ImGui::End();

    DrawModals();
}

void HubApp::DrawLogo(ImVec2 pos, float box, bool editorLogo) {
    SDL_Texture* tex = (editorLogo && m_editorLogo) ? m_editorLogo : m_logo;
    const int tw = (editorLogo && m_editorLogo) ? m_editorLogoW : m_logoW;
    const int th = (editorLogo && m_editorLogo) ? m_editorLogoH : m_logoH;
    if (!tex) return;
    const float aspect = th > 0 ? float(tw) / float(th) : 1.0f;
    const float w = aspect >= 1.0f ? box : box * aspect, h = aspect >= 1.0f ? box / aspect : box;
    ImGui::GetWindowDrawList()->AddImage(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(tex)),
        ImVec2(pos.x + (box - w) * 0.5f, pos.y + (box - h) * 0.5f), ImVec2(pos.x + (box + w) * 0.5f, pos.y + (box + h) * 0.5f));
}

void HubApp::DrawTopBar(float width) {
    const float h = S(44);
    float x = S(16);
    if (m_logo) {
        // a lighter tile so the dark corners of the icon do not vanish into the bar
        const ImVec2 t0(x, (h - S(30)) * 0.5f);
        ImGui::GetWindowDrawList()->AddRectFilled(t0, ImVec2(t0.x + S(30), t0.y + S(30)), IM_COL32(38, 38, 38, 255), S(7));
        DrawLogo(ImVec2(t0.x + S(2), t0.y + S(2)), S(26));
        x += S(30) + S(10);
    }
    const std::string name = "SAGE Hub";
    const ImVec2 ts = TextSize(g_bold, 19, name);
    Text(g_bold, 19, ImVec2(x, (h - ts.y) * 0.5f), Col::Text, name);
    x += ts.x;

    // sidebar toggle sits over the main panel's left edge, like the Unity Hub
    const float box = S(30);
    if (IconButton("##toggle", Icon::SidebarToggle, ImVec2(x + S(22), (h - box) * 0.5f), box, 16)) {
        m_store.settings.sidebarCollapsed = !m_store.settings.sidebarCollapsed;
        m_store.Save();
    }
    if (IconButton("##prefs", Icon::Gear, ImVec2(width - S(16) - box, (h - box) * 0.5f), box, 17)) OpenModal(Modal::Preferences);
}

void HubApp::DrawBanner(float y, float width) {
    const float h = S(48);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(ImVec2(0, y), ImVec2(width, y + h), IM_COL32(0, 0, 0, 255));

    const std::vector<Banner> list = Banners();
    if (list.size() > 1 && m_time - m_bannerSince > 7.0) { m_bannerIndex = (m_bannerIndex + 1) % int(list.size()); m_bannerSince = m_time; }
    m_bannerIndex = std::clamp(m_bannerIndex, 0, int(list.size()) - 1);
    const Banner& b = list[size_t(m_bannerIndex)];

    // icon
    const float icon = S(26);
    if (m_logo) {
        const ImVec2 t0(S(14), y + (h - S(30)) * 0.5f);
        dl->AddRectFilled(t0, ImVec2(t0.x + S(30), t0.y + S(30)), IM_COL32(38, 38, 38, 255), S(7));
        DrawLogo(ImVec2(S(16), y + (h - icon) * 0.5f), icon, true);   // the banner is about the editor build
    }
    else DrawIcon(dl, Icon::Info, ImVec2(S(29), y + h * 0.5f), S(18), Col::Text2);

    float x = S(16) + icon + S(14);
    const ImVec2 bs = TextSize(g_bold, 14, b.bold);
    Text(g_bold, 14, ImVec2(x, y + (h - bs.y) * 0.5f - S(1)), Col::Text, b.bold);
    x += bs.x + S(6);
    const float rightReserve = S(70) + (b.action.empty() ? 0.0f : ButtonWidth(b.action) + S(10));
    Text(g_body, 14, ImVec2(x, y + (h - bs.y) * 0.5f - S(1)), IM_COL32(205, 205, 205, 255), Ellipsize(g_body, 14, b.text, width - x - rightReserve));

    float rx = width - S(16) - S(28);
    if (IconButton("##banner_close", Icon::Close, ImVec2(rx, y + (h - S(28)) * 0.5f), S(28), 14)) m_bannersHidden = true;
    if (!b.action.empty()) {
        const float bw = ButtonWidth(b.action), bh = S(28);
        rx -= S(10) + bw;
        if (Button("##banner_action", b.action, ImVec2(rx, y + (h - bh) * 0.5f), ImVec2(bw, bh), ButtonStyle::Outline)) LocateEditor();
    }
    if (list.size() > 1) {
        const float gap = S(14), total = gap * float(list.size() - 1);
        for (size_t i = 0; i < list.size(); ++i)
            dl->AddCircleFilled(ImVec2(width * 0.5f - total * 0.5f + gap * float(i), y + h - S(7)), S(2.4f),
                                int(i) == m_bannerIndex ? IM_COL32(230, 230, 230, 255) : IM_COL32(110, 110, 110, 255));
    }
}

void HubApp::DrawSidebar(ImVec2 pos) {
    struct Item { Page page; const char* label; Icon icon; };
    std::vector<Item> items;
    if (SetupVisible()) items.push_back({ Page::Setup, "Get set up", Icon::Setup });
    items.push_back({ Page::Projects, "Projects", Icon::Folder });
    items.push_back({ Page::Templates, "Templates", Icon::Grid });
    items.push_back({ Page::Installs, "Installs", Icon::Stack });

    const bool collapsed = m_store.settings.sidebarCollapsed;
    const float w = collapsed ? S(52) : S(152), itemH = S(32), pad = S(6);
    const float h = pad * 2 + itemH * float(items.size()) + S(1) * float(items.size() - 1);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(pos, ImVec2(pos.x + w, pos.y + h), Col::Panel, S(10));
    dl->AddRect(ImVec2(pos.x + 0.5f, pos.y + 0.5f), ImVec2(pos.x + w - 0.5f, pos.y + h - 0.5f), Col::Border, S(10), 0, 1.0f);

    float y = pos.y + pad;
    for (const Item& item : items) {
        const ImVec2 min(pos.x + pad, y), size(w - pad * 2, itemH);
        bool hovered = false;
        const bool clicked = Hit(item.label, min, size, &hovered);
        // the project page stays highlighted while "New project" is open
        const bool selected = m_page == item.page || (m_page == Page::NewProject && item.page == Page::Projects);
        if (selected) dl->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), Col::NavSelect, S(7));
        else if (hovered) dl->AddRectFilled(min, ImVec2(min.x + size.x, min.y + size.y), Col::NavHover, S(7));
        DrawIcon(dl, item.icon, ImVec2(min.x + S(18), min.y + size.y * 0.5f), S(15), selected ? Col::Text : Col::Text2);
        if (!collapsed) Text(selected ? g_bold : g_body, 14, ImVec2(min.x + S(38), min.y + (size.y - S(14)) * 0.5f - S(1)), selected ? Col::Text : IM_COL32(215, 215, 215, 255), item.label);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (clicked) Go(item.page);
        y += itemH + S(1);
    }
}

void HubApp::DrawToasts(float width, float height) {
    m_toasts.erase(std::remove_if(m_toasts.begin(), m_toasts.end(), [&](const Toast& t) { return t.until < m_time; }), m_toasts.end());
    float y = height - S(28);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it) {
        const ImVec2 ts = TextSize(g_body, 14, it->text);
        const float w = ts.x + S(44), h = S(40);
        y -= h;
        const ImVec2 min((width - w) * 0.5f, y), max(min.x + w, y + h);
        dl->AddRectFilled(ImVec2(min.x, min.y + S(2)), ImVec2(max.x, max.y + S(2)), IM_COL32(0, 0, 0, 90), S(8));
        dl->AddRectFilled(min, max, IM_COL32(46, 46, 46, 255), S(8));
        dl->AddRect(min, max, IM_COL32(74, 74, 74, 255), S(8));
        dl->AddRectFilled(ImVec2(min.x + S(10), min.y + S(11)), ImVec2(min.x + S(13), max.y - S(11)), it->error ? Col::Red : Col::Blue, S(2));
        dl->AddText(g_body, S(14), ImVec2(min.x + S(24), min.y + (h - ts.y) * 0.5f), Col::Text, it->text.c_str());
        y -= S(8);
    }
}

void HubApp::DrawEmptyState(ImVec2 c, Icon icon, const std::string& title, const std::string& text, float maxWidth) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawIcon(dl, icon, ImVec2(c.x, c.y - S(46)), S(30), Col::Text2, 1.4f);
    const ImVec2 ts = TextSize(g_bold, 15, title);
    Text(g_bold, 15, ImVec2(c.x - ts.x * 0.5f, c.y - S(18)), Col::Text, title);
    const float h = WrappedHeight(g_body, 14, text, maxWidth);
    // centred wrapped lines
    const float lineH = S(14) * 1.35f;
    std::string rest = text, line;
    float y = c.y + S(6);
    (void)h; (void)lineH;
    // simple greedy wrap
    size_t pos = 0;
    while (pos < rest.size()) {
        size_t next = rest.find(' ', pos);
        std::string word = rest.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        const std::string trial = line.empty() ? word : line + " " + word;
        if (!line.empty() && TextSize(g_body, 14, trial).x > maxWidth) {
            const ImVec2 ls = TextSize(g_body, 14, line);
            Text(g_body, 14, ImVec2(c.x - ls.x * 0.5f, y), Col::Text2, line);
            y += ls.y + S(3);
            line = word;
        } else line = trial;
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    if (!line.empty()) {
        const ImVec2 ls = TextSize(g_body, 14, line);
        Text(g_body, 14, ImVec2(c.x - ls.x * 0.5f, y), Col::Text2, line);
    }
}

// =====================================================================================================================
//  Projects
// =====================================================================================================================
void HubApp::PageProjects(ImVec2 o, ImVec2 size) {
    const float pad = S(22);
    const float x0 = o.x + pad, x1 = o.x + size.x - pad;
    float y = o.y + S(20);
    Text(g_bold, 26, ImVec2(x0, y), Col::Text, "Projects");

    // ---- header controls ----
    const float ch = S(32), cy = y - S(1);
    const float newW = ButtonWidth("New project", 16);
    const float addW = ButtonWidth("Add", 12) + S(22);
    float right = x1;
    if (Button("##new", "New project", ImVec2(right - newW, cy), ImVec2(newW, ch), ButtonStyle::Primary)) { BeginNewProject(); Go(Page::NewProject); }
    right -= newW + S(8);
    if (Button("##add", "Add", ImVec2(right - addW, cy), ImVec2(addW, ch), ButtonStyle::Outline)) ImGui::OpenPopup("add_menu");
    DrawIcon(ImGui::GetWindowDrawList(), Icon::ChevronDown, ImVec2(right - S(16), cy + ch * 0.5f), S(11), Col::Text);
    if (BeginMenuPopup("add_menu", ImVec2(right - S(210) + addW, cy + ch + S(4)), S(210))) {
        if (MenuItem("Add project from disk")) { m_pickAddProject.ShowFolder(m_window, m_store.ProjectsFolder()); ImGui::CloseCurrentPopup(); }
        EndMenuPopup();
    }
    right -= addW + S(8);
    DrawSearch("##psearch", m_projectSearch, sizeof(m_projectSearch), right, cy, S(210), ch);

    y = cy + ch + S(18);

    // ---- editor filter ----
    const bool any = !m_store.projects.empty();
    if (any) {
        const EditorInstall* f = m_store.FindInstall(m_editorFilter);
        const std::string label = f ? "Editor: " + VersionLabel(f) : "Editor version";
        const ImVec2 fp(x0, y);
        if (DropdownButton("##fed", label, fp, ImVec2(S(176), S(32)), !m_store.installs.empty())) ImGui::OpenPopup("ed_filter");
        if (BeginMenuPopup("ed_filter", ImVec2(fp.x, fp.y + S(36)), S(220))) {
            if (MenuItem("All editors", m_editorFilter.empty())) { m_editorFilter.clear(); ImGui::CloseCurrentPopup(); }
            for (const EditorInstall& e : m_store.installs)
                if (MenuItem(InstallTitle(e).c_str(), e.path == m_editorFilter)) { m_editorFilter = e.path; ImGui::CloseCurrentPopup(); }
            EndMenuPopup();
        }
        float fx = fp.x + S(176) + S(8);
        {
            const std::string pl = FilterLabel("Platform", m_platformFilter);
            const float pw = std::max(S(120), TextSize(g_bold, 13, pl).x + S(46));
            const ImVec2 pp(fx, y);
            if (DropdownButton("##fplat", pl, pp, ImVec2(pw, S(32)))) ImGui::OpenPopup("plat_filter");
            if (BeginMenuPopup("plat_filter", ImVec2(pp.x, pp.y + S(36)), S(200))) {
                for (const char* p : kPlatforms)
                    if (MenuItem(p, HasValue(m_platformFilter, p))) Toggle(m_platformFilter, p);
                if (!m_platformFilter.empty()) { MenuSeparator(); if (MenuItem("Clear")) { m_platformFilter.clear(); ImGui::CloseCurrentPopup(); } }
                EndMenuPopup();
            }
            fx += pw + S(8);
        }
        const std::vector<std::string> allTags = m_store.AllTags();
        m_tagFilter.erase(std::remove_if(m_tagFilter.begin(), m_tagFilter.end(), [&](const std::string& t) { return !HasValue(allTags, t); }), m_tagFilter.end());
        if (!allTags.empty()) {
            const std::string tl = FilterLabel("Tags", m_tagFilter);
            const float tw = std::max(S(100), TextSize(g_bold, 13, tl).x + S(46));
            const ImVec2 tp(fx, y);
            if (DropdownButton("##ftag", tl, tp, ImVec2(tw, S(32)))) ImGui::OpenPopup("tag_filter");
            if (BeginMenuPopup("tag_filter", ImVec2(tp.x, tp.y + S(36)), S(220))) {
                for (const std::string& t : allTags)
                    if (MenuItem(t.c_str(), HasValue(m_tagFilter, t))) Toggle(m_tagFilter, t);
                if (!m_tagFilter.empty()) { MenuSeparator(); if (MenuItem("Clear")) { m_tagFilter.clear(); ImGui::CloseCurrentPopup(); } }
                EndMenuPopup();
            }
        }
        y += S(32) + S(14);
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (!any) {
        const ImVec2 c(o.x + size.x * 0.5f, o.y + size.y * 0.5f - S(10));
        DrawEmptyState(c, Icon::Cube, "No projects", "Create a new project or add an existing one from disk to get started.", S(420));
        const float bw1 = ButtonWidth("Add from disk", 16), bw2 = ButtonWidth("New project", 16), bh = S(32);
        const float tot = bw1 + bw2 + S(10), bx = c.x - tot * 0.5f, by = c.y + S(58);
        if (Button("##empty_add", "Add from disk", ImVec2(bx, by), ImVec2(bw1, bh), ButtonStyle::Outline)) m_pickAddProject.ShowFolder(m_window, m_store.ProjectsFolder());
        if (Button("##empty_new", "New project", ImVec2(bx + bw1 + S(10), by), ImVec2(bw2, bh), ButtonStyle::Primary)) { BeginNewProject(); Go(Page::NewProject); }
        return;
    }

    // ---- columns ----
    const float headerH = S(38), rowH = S(60);
    const float actW = S(56), modW = S(150), edW = S(170);
    float platW = S(130);
    if (x1 - x0 < S(800)) platW = 0;
    const float actX = x1 - actW, modX = actX - modW, edX = modX - edW, platX = edX - platW;
    const float starX = x0 + S(10), nameX = x0 + S(56);
    const float nameW = platX - nameX - S(14);

    dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + headerH), Col::TableHead, S(7));
    auto headText = [&](float x, const char* t) {
        const ImVec2 ts = TextSize(g_bold, 13, t);
        Text(g_bold, 13, ImVec2(x, y + (headerH - ts.y) * 0.5f), Col::Text2, t);
        return ts.x;
    };
    {
        bool hov = false;
        if (Hit("##hname", ImVec2(nameX - S(6), y), ImVec2(S(110), headerH), &hov)) { if (m_sortKey == 1) m_sortAscending = !m_sortAscending; else { m_sortKey = 1; m_sortAscending = true; } }
        const float tw = headText(nameX, "Name");
        if (m_sortKey == 1) DrawIcon(dl, m_sortAscending ? Icon::ChevronUp : Icon::ChevronDown, ImVec2(nameX + tw + S(14), y + headerH * 0.5f), S(11), Col::Text2);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    if (platW > 0) headText(platX, "Platform");
    headText(edX, "Editor version");
    {
        bool hov = false;
        if (Hit("##hmod", ImVec2(modX - S(6), y), ImVec2(S(110), headerH), &hov)) { if (m_sortKey == 0) m_sortAscending = !m_sortAscending; else { m_sortKey = 0; m_sortAscending = false; } }
        const float tw = headText(modX, "Modified");
        if (m_sortKey == 0) DrawIcon(dl, m_sortAscending ? Icon::ChevronUp : Icon::ChevronDown, ImVec2(modX + tw + S(14), y + headerH * 0.5f), S(11), Col::Text2);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    // ---- rows ----
    std::vector<int> order;
    for (int i = 0; i < int(m_store.projects.size()); ++i) {
        const ProjectRow& r = m_store.projects[size_t(i)];
        bool tagMatch = false;
        for (const std::string& t : r.tags) if (Contains(t, m_projectSearch)) tagMatch = true;
        if (!Contains(r.name, m_projectSearch) && !Contains(r.path, m_projectSearch) && !tagMatch) continue;
        if (!m_platformFilter.empty() && !HasValue(m_platformFilter, PlatformOf(r))) continue;
        if (!m_tagFilter.empty()) {
            bool all = true;
            for (const std::string& t : m_tagFilter) if (!HasValue(r.tags, t)) all = false;
            if (!all) continue;
        }
        if (!m_editorFilter.empty()) { const EditorInstall* e = m_store.InstallFor(r); if (!e || e->path != m_editorFilter) continue; }
        order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const ProjectRow& ra = m_store.projects[size_t(a)]; const ProjectRow& rb = m_store.projects[size_t(b)];
        if (ra.favorite != rb.favorite) return ra.favorite;
        if (m_sortKey == 1) {
            const std::string na = Lower(ra.name), nb = Lower(rb.name);
            return m_sortAscending ? na < nb : na > nb;
        }
        return m_sortAscending ? ra.modified < rb.modified : ra.modified > rb.modified;
    });

    const float rowsTop = y + headerH + S(2);
    if (order.empty()) {
        DrawEmptyState(ImVec2(o.x + size.x * 0.5f, rowsTop + (o.y + size.y - rowsTop) * 0.4f), Icon::Search, "No matching projects", "Nothing in your list matches that search or filter.", S(380));
        return;
    }

    ImGui::SetCursorScreenPos(ImVec2(x0, rowsTop));
    ImGui::BeginChild("##rows", ImVec2(x1 - x0, o.y + size.y - rowsTop - S(10)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const ImVec2 base = ImGui::GetCursorScreenPos();
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    const float rowW = x1 - x0;
    std::string openPath, removePath;

    for (size_t n = 0; n < order.size(); ++n) {
        const ProjectRow& r = m_store.projects[size_t(order[n])];
        ImGui::PushID(order[n]);
        const ImVec2 rmin(base.x, base.y + rowH * float(n)), rmax(rmin.x + rowW, rmin.y + rowH);
        bool rowHover = false;
        ImGui::SetNextItemAllowOverlap();   // the star, drop-downs and menu button sit on top of the row and must get their own clicks
        const bool rowClick = Hit("##row", rmin, ImVec2(rowW, rowH), &rowHover);
        if (rowHover) cdl->AddRectFilled(rmin, rmax, IM_COL32(30, 30, 30, 255), S(7));
        cdl->AddLine(ImVec2(rmin.x + S(4), rmax.y - 0.5f), ImVec2(rmax.x - S(4), rmax.y - 0.5f), Col::Line);

        const float midY = rmin.y + rowH * 0.5f;
        // favourite
        {
            bool sh = false;
            const float box = S(30);
            if (Hit("##star", ImVec2(starX - S(4), midY - box * 0.5f), ImVec2(box, box), &sh)) m_store.SetFavorite(r.path, !r.favorite);
            DrawIcon(cdl, r.favorite ? Icon::StarFilled : Icon::Star, ImVec2(starX + S(11), midY), S(15), r.favorite ? Col::Yellow : (sh ? Col::Text : Col::Text3));
        }
        // name + path
        const ImU32 nameCol = r.exists ? Col::Text : Col::Text2;
        {
            const std::string shown = Ellipsize(g_bold, 14.5f, r.name, nameW);
            Text(g_bold, 14.5f, ImVec2(nameX, rmin.y + S(12)), nameCol, shown);
            float cx = nameX + TextSize(g_bold, 14.5f, shown).x + S(10);
            for (const std::string& t : r.tags) {
                const float need = TextSize(g_bold, 11.5f, t).x + S(14);
                if (cx + need > nameX + nameW) break;
                float cw = 0;
                Chip(cdl, ImVec2(cx, rmin.y + S(11)), t, &cw);
                cx += cw + S(5);
            }
        }
        const std::string sub = r.exists ? ShortPath(r.path) : "Not found: " + ShortPath(r.path);
        Text(g_body, 12.5f, ImVec2(nameX, rmin.y + S(33)), r.exists ? Col::Text3 : Col::Red, Ellipsize(g_body, 12.5f, sub, nameW));
        // platform
        if (platW > 0) {
            bool ph = false;
            const ImVec2 pp(platX - S(8), midY - S(16)), ps(platW - S(8), S(32));
            if (Hit("##plat", pp, ps, &ph)) ImGui::OpenPopup("plat_menu");
            if (ph) { UI::Frame(pp, ps, 0, IM_COL32(70, 70, 70, 255), 6); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
            Text(g_body, 14, ImVec2(platX, midY - S(8)), Col::Text2, PlatformOf(r));
            DrawIcon(cdl, Icon::UpDown, ImVec2(pp.x + ps.x - S(14), midY), S(12), Col::Text3);
            if (BeginMenuPopup("plat_menu", ImVec2(pp.x, pp.y + ps.y + S(4)), S(210))) {
                for (const char* p : kPlatforms)
                    if (MenuItem(p, PlatformOf(r) == p)) { m_store.SetPlatform(r.path, p); ImGui::CloseCurrentPopup(); }
                MenuSeparator();
                if (MenuItem("Manage modules")) {
                    ShowMessage("Platform modules", "The editor builds for the system it runs on. Extra platform modules are not available yet, so the platform you pick here is only remembered for this project.");
                    ImGui::CloseCurrentPopup();
                }
                EndMenuPopup();
            }
        }
        // editor version (a drop-down)
        {
            const EditorInstall* e = m_store.InstallFor(r);
            bool eh = false;
            const ImVec2 ep(edX - S(8), midY - S(16)), es(edW - S(8), S(32));
            if (Hit("##ed", ep, es, &eh)) ImGui::OpenPopup("ed_menu");
            if (eh) { UI::Frame(ep, es, 0, IM_COL32(70, 70, 70, 255), 6); ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
            Text(g_body, 14, ImVec2(edX, midY - S(8)), e ? Col::Text : Col::Red, VersionLabel(e));
            DrawIcon(cdl, Icon::UpDown, ImVec2(ep.x + es.x - S(14), midY), S(12), Col::Text3);
            if (BeginMenuPopup("ed_menu", ImVec2(ep.x, ep.y + es.y + S(4)), S(220))) {
                if (m_store.installs.empty()) MenuItem("No editors installed", false, false);
                for (const EditorInstall& ins : m_store.installs)
                    if (MenuItem(InstallTitle(ins).c_str(), e && e->path == ins.path)) { m_store.SetProjectEditor(r.path, ins.path); ImGui::CloseCurrentPopup(); }
                EndMenuPopup();
            }
        }
        // modified
        Text(g_body, 14, ImVec2(modX, midY - S(8)), Col::Text2, AgeString(r.modified));
        // more
        {
            const float box = S(32);
            const ImVec2 mp(actX + S(8), midY - box * 0.5f);
            if (IconButton("##more", Icon::Ellipsis, mp, box, 16)) ImGui::OpenPopup("row_menu");
            if (BeginMenuPopup("row_menu", ImVec2(mp.x + box - S(230), mp.y + box + S(4)), S(230))) {
                if (MenuItem("Open", false, r.exists)) { openPath = r.path; ImGui::CloseCurrentPopup(); }
                if (MenuItem(FileManagerName().c_str(), false, r.exists)) { ShowInFileManager(r.path); ImGui::CloseCurrentPopup(); }
                if (MenuItem(r.favorite ? "Remove from favorites" : "Add to favorites")) { m_store.SetFavorite(r.path, !r.favorite); ImGui::CloseCurrentPopup(); }
                if (MenuItem("Add command line arguments", !r.commandLine.empty())) {
                    m_editKind = EditKind::CommandLine; m_editProject = r.path; CopyTo(m_editBuf, sizeof(m_editBuf), r.commandLine);
                    OpenModal(Modal::TextEdit); ImGui::CloseCurrentPopup();
                }
                if (MenuItem("Set project display name")) {
                    m_editKind = EditKind::DisplayName; m_editProject = r.path; CopyTo(m_editBuf, sizeof(m_editBuf), r.name);
                    OpenModal(Modal::TextEdit); ImGui::CloseCurrentPopup();
                }
                if (MenuItem("Manage tags")) {
                    m_editProject = r.path; m_editTags = r.tags; m_tagBuf[0] = 0;
                    OpenModal(Modal::Tags); ImGui::CloseCurrentPopup();
                }
                if (MenuItem("Save project as custom template", false, r.exists)) {
                    m_tmplName[0] = 0; m_tmplDesc[0] = 0; m_tmplError.clear(); m_tmplProject = r.path;
                    OpenModal(Modal::NewTemplate); ImGui::CloseCurrentPopup();
                }
                MenuSeparator();
                if (MenuItem("Remove from list", false, true, true)) { removePath = r.path; ImGui::CloseCurrentPopup(); }
                EndMenuPopup();
            }
        }
        if (rowClick) {
            if (r.exists) openPath = r.path;
            else {
                const std::string gone = r.path;
                Confirm("Project not found", "The folder for \"" + r.name + "\" was moved or deleted:\n" + gone + "\n\nRemove it from the list? Nothing on disk is touched. If you only moved it, use Add > Add project from disk instead.", "Remove from list",
                        [this, gone] { m_store.RemoveProject(gone); Notify("Removed from the list."); });
            }
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(base);
    ImGui::Dummy(ImVec2(rowW, rowH * float(order.size())));
    ImGui::EndChild();

    if (!removePath.empty()) { m_store.RemoveProject(removePath); Notify("Removed from the list. The project folder was not touched."); }
    if (!openPath.empty()) OpenProject(openPath);
}

// =====================================================================================================================
//  Templates
// =====================================================================================================================
void HubApp::PageTemplates(ImVec2 o, ImVec2 size) {
    const float pad = S(22);
    const float x0 = o.x + pad, x1 = o.x + size.x - pad;
    float y = o.y + S(20);
    Text(g_bold, 26, ImVec2(x0, y), Col::Text, "Templates");

    const float ch = S(32), cy = y - S(1);
    const float nw = ButtonWidth("New template", 16);
    if (Button("##newtmpl", "New template", ImVec2(x1 - nw, cy), ImVec2(nw, ch), ButtonStyle::Primary)) {
        if (m_store.projects.empty()) ShowMessage("No projects yet", "A template is made from an existing project. Create or add a project first.");
        else {
            m_tmplName[0] = 0; m_tmplDesc[0] = 0; m_tmplError.clear();
            m_tmplProject = m_store.projects.front().path;
            OpenModal(Modal::NewTemplate);
        }
    }
    DrawSearch("##tsearch", m_templateSearch, sizeof(m_templateSearch), x1 - nw - S(8), cy, S(210), ch);

    std::vector<Template> mine;
    for (const Template& t : m_store.Templates())
        if (t.kind == Template::Kind::Custom && (Contains(t.name, m_templateSearch) || Contains(t.description, m_templateSearch))) mine.push_back(t);

    const float top = cy + ch + S(22);
    if (mine.empty()) {
        const bool searching = m_templateSearch[0] != 0;
        DrawEmptyState(ImVec2(o.x + size.x * 0.5f, o.y + size.y * 0.5f - S(10)), Icon::Ghost,
                       searching ? "No matching templates" : "No custom templates",
                       searching ? "Nothing matches that search." : "Create a template from an existing project to reuse your setup and get started faster.", S(420));
        return;
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rowH = S(66);
    ImGui::SetCursorScreenPos(ImVec2(x0, top));
    ImGui::BeginChild("##tmpls", ImVec2(x1 - x0, o.y + size.y - top - S(10)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const ImVec2 base = ImGui::GetCursorScreenPos();
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    std::string deleteName; int useIndex = -1;
    for (size_t i = 0; i < mine.size(); ++i) {
        ImGui::PushID(int(i));
        const ImVec2 rmin(base.x, base.y + rowH * float(i)), rmax(rmin.x + (x1 - x0), rmin.y + rowH);
        bool hov = false;
        Hit("##row", rmin, ImVec2(x1 - x0, rowH), &hov);
        if (hov) cdl->AddRectFilled(rmin, rmax, IM_COL32(30, 30, 30, 255), S(7));
        cdl->AddLine(ImVec2(rmin.x + S(4), rmax.y - 0.5f), ImVec2(rmax.x - S(4), rmax.y - 0.5f), Col::Line);
        cdl->AddRectFilled(ImVec2(rmin.x + S(10), rmin.y + S(13)), ImVec2(rmin.x + S(50), rmin.y + S(53)), IM_COL32(120, 96, 60, 255), S(8));
        DrawIcon(cdl, Icon::Cube, ImVec2(rmin.x + S(30), rmin.y + S(33)), S(20), IM_COL32(255, 255, 255, 235));
        Text(g_bold, 14.5f, ImVec2(rmin.x + S(66), rmin.y + S(15)), Col::Text, mine[i].name);
        Text(g_body, 13, ImVec2(rmin.x + S(66), rmin.y + S(37)), Col::Text3, Ellipsize(g_body, 13, mine[i].description, (x1 - x0) - S(150)));
        const float box = S(32);
        const ImVec2 mp(rmax.x - box - S(10), rmin.y + (rowH - box) * 0.5f);
        if (IconButton("##more", Icon::Ellipsis, mp, box, 16)) ImGui::OpenPopup("tmenu");
        if (BeginMenuPopup("tmenu", ImVec2(mp.x + box - S(230), mp.y + box + S(4)), S(230))) {
            if (MenuItem("New project from this template")) { useIndex = int(i); ImGui::CloseCurrentPopup(); }
            MenuSeparator();
            if (MenuItem("Delete template", false, true, true)) { deleteName = mine[i].name; ImGui::CloseCurrentPopup(); }
            EndMenuPopup();
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(base);
    ImGui::Dummy(ImVec2(x1 - x0, rowH * float(mine.size())));
    ImGui::EndChild();
    (void)dl;

    if (useIndex >= 0) {
        BeginNewProject();
        for (size_t i = 0; i < m_templates.size(); ++i) if (m_templates[i].kind == Template::Kind::Custom && m_templates[i].name == mine[size_t(useIndex)].name) m_selectedTemplate = int(i);
        m_backPage = Page::Templates;
        Go(Page::NewProject);
    }
    if (!deleteName.empty()) {
        Confirm("Delete template", "Delete the template \"" + deleteName + "\"? Projects made from it are not affected.", "Delete", [this, deleteName] {
            m_store.RemoveTemplate(deleteName);
            Notify("Template deleted");
        });
    }
}

// =====================================================================================================================
//  Installs
// =====================================================================================================================
void HubApp::PageInstalls(ImVec2 o, ImVec2 size) {
    const float pad = S(22);
    const float x0 = o.x + pad, x1 = o.x + size.x - pad;
    float y = o.y + S(20);
    Text(g_bold, 26, ImVec2(x0, y), Col::Text, "Installs");

    const float ch = S(32), cy = y - S(1);
    const float iw = ButtonWidth("Install Editor", 16), lw = ButtonWidth("Locate", 16);
    float right = x1;
    if (Button("##install", "Install Editor", ImVec2(right - iw, cy), ImVec2(iw, ch), ButtonStyle::Primary)) { m_installDialogTab = 1; OpenModal(Modal::InstallEditor); }
    right -= iw + S(8);
    if (Button("##locate", "Locate", ImVec2(right - lw, cy), ImVec2(lw, ch), ButtonStyle::Outline)) LocateEditor();
    right -= lw + S(8);
    DrawSearch("##isearch", m_installSearch, sizeof(m_installSearch), right, cy, S(210), ch);

    ImDrawList* dl = ImGui::GetWindowDrawList();

    // tabs
    y = cy + ch + S(22);
    const char* tabs[] = { "All", "Official releases", "Pre-releases" };
    float tx = x0;
    for (int i = 0; i < 3; ++i) {
        const float tw = TextSize(g_bold, 14, tabs[i]).x;
        bool hov = false;
        if (Hit((std::string("##tab") + tabs[i]).c_str(), ImVec2(tx - S(8), y), ImVec2(tw + S(16), S(34)), &hov)) m_installTab = i;
        Text(g_bold, 14, ImVec2(tx, y + S(5)), m_installTab == i ? Col::Text : (hov ? Col::Text2 : Col::Text3), tabs[i]);
        if (m_installTab == i) dl->AddRectFilled(ImVec2(tx - S(2), y + S(32)), ImVec2(tx + tw + S(2), y + S(34)), Col::Blue);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        tx += tw + S(34);
    }
    dl->AddLine(ImVec2(x0, y + S(33.5f)), ImVec2(x1, y + S(33.5f)), Col::Line);
    y += S(52);

    std::vector<const EditorInstall*> list;
    for (const EditorInstall& e : m_store.installs) {
        if (m_installTab == 1 && e.prerelease) continue;
        if (m_installTab == 2 && !e.prerelease) continue;
        if (!Contains(InstallTitle(e) + " " + e.path, m_installSearch)) continue;
        list.push_back(&e);
    }

    if (list.empty()) {
        const ImVec2 c(o.x + size.x * 0.5f, y + (o.y + size.y - y) * 0.38f);
        if (m_store.installs.empty()) {
            DrawEmptyState(c, Icon::Stack, "No editors installed", "Locate a SAGE Editor on this computer to open your projects.", S(420));
            const float bw = ButtonWidth("Locate editor", 16);
            if (Button("##empty_loc", "Locate editor", ImVec2(c.x - bw * 0.5f, c.y + S(58)), ImVec2(bw, S(32)), ButtonStyle::Primary)) LocateEditor();
        } else if (m_installTab == 1) {
            DrawEmptyState(c, Icon::Stack, "No official releases", "SAGE is in pre-release, so there are no official editors yet.", S(420));
        } else {
            DrawEmptyState(c, Icon::Search, "No matching installs", "Nothing matches that search.", S(380));
        }
        return;
    }

    Text(g_bold, 12, ImVec2(x0, y), Col::Text3, "PRE-RELEASE");
    y += S(26);

    ImGui::SetCursorScreenPos(ImVec2(x0, y));
    ImGui::BeginChild("##installs", ImVec2(x1 - x0, o.y + size.y - y - S(10)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const ImVec2 base = ImGui::GetCursorScreenPos();
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    const float cardH = S(86), cardGap = S(10), cardW = x1 - x0 - S(12);
    std::string removePath, defaultPath, showPath;
    for (size_t i = 0; i < list.size(); ++i) {
        const EditorInstall& e = *list[i];
        ImGui::PushID(int(i));
        const ImVec2 cmin(base.x, base.y + (cardH + cardGap) * float(i));
        UI::Frame(cmin, ImVec2(cardW, cardH), Col::Panel, Col::Border, 10);
        // icon
        const ImVec2 imin(cmin.x + S(18), cmin.y + (cardH - S(44)) * 0.5f);
        cdl->AddRectFilled(imin, ImVec2(imin.x + S(44), imin.y + S(44)), IM_COL32(32, 32, 32, 255), S(9));
        if (m_logo) DrawLogo(ImVec2(imin.x + S(4), imin.y + S(4)), S(36), true); else DrawIcon(cdl, Icon::Cube, ImVec2(imin.x + S(22), imin.y + S(22)), S(22), Col::Text2);
        // title + chips
        const float tx2 = cmin.x + S(76);
        const std::string title = InstallTitle(e);
        const ImVec2 ts = TextSize(g_bold, 16, title);
        Text(g_bold, 16, ImVec2(tx2, cmin.y + S(17)), Col::Text, title);
        float cx = tx2 + ts.x + S(10), cw = 0;
        Chip(cdl, ImVec2(cx, cmin.y + S(19)), HostArchLabel(), &cw); cx += cw + S(6);
        Chip(cdl, ImVec2(cx, cmin.y + S(19)), "Pre-release", &cw); cx += cw + S(6);
        const bool isDefault = m_store.DefaultInstall() && m_store.DefaultInstall()->path == e.path;
        if (isDefault) Chip(cdl, ImVec2(cx, cmin.y + S(19)), "Default", &cw, Col::Blue, IM_COL32(255, 255, 255, 255));
        const float manageW = ButtonWidth("Manage", 14) + S(26);
        Text(g_body, 13, ImVec2(tx2, cmin.y + S(48)), Col::Text3, Ellipsize(g_body, 13, ShortPath(e.path), cardW - S(76) - manageW - S(40)));
        // manage
        const ImVec2 mp(cmin.x + cardW - S(18) - manageW, cmin.y + (cardH - S(32)) * 0.5f);
        if (Button("##manage", "Manage", mp, ImVec2(manageW, S(32)), ButtonStyle::Outline)) ImGui::OpenPopup("manage_menu");
        DrawIcon(cdl, Icon::ChevronDown, ImVec2(mp.x + manageW - S(16), mp.y + S(16)), S(11), Col::Text);
        if (BeginMenuPopup("manage_menu", ImVec2(mp.x + manageW - S(230), mp.y + S(36)), S(230))) {
            if (MenuItem(FileManagerName().c_str())) { showPath = ::Sage::PathToUtf8(fs::path(::Sage::PathFromUtf8(e.path)).parent_path()); ImGui::CloseCurrentPopup(); }
            if (MenuItem("Make default", false, !isDefault)) { defaultPath = e.path; ImGui::CloseCurrentPopup(); }
            MenuSeparator();
            if (MenuItem("Remove from Hub", false, true, true)) { removePath = e.path; ImGui::CloseCurrentPopup(); }
            EndMenuPopup();
        }
        ImGui::PopID();
    }
    ImGui::SetCursorScreenPos(base);
    ImGui::Dummy(ImVec2(cardW, (cardH + cardGap) * float(list.size())));
    ImGui::EndChild();

    if (!showPath.empty()) ShowInFileManager(showPath);
    if (!defaultPath.empty()) { m_store.settings.defaultEditor = defaultPath; m_store.Save(); Notify("Default editor changed"); }
    if (!removePath.empty()) {
        Confirm("Remove editor", "Remove this editor from the Hub? The editor itself is not deleted, you can locate it again later.", "Remove", [this, removePath] {
            m_store.RemoveInstall(removePath);
            Notify("Editor removed from the Hub");
        });
    }
}

// =====================================================================================================================
//  New project
// =====================================================================================================================
void HubApp::PageNewProject(ImVec2 o, ImVec2 size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = S(22);
    const float panelW = S(330);
    const float px = o.x + size.x - panelW;                 // right-hand details panel
    const float x0 = o.x + pad, x1 = px - pad;
    float y = o.y + S(20);

    if (IconButton("##back", Icon::ArrowLeft, ImVec2(x0 - S(6), y - S(1)), S(34), 18)) { Go(m_backPage); return; }
    Text(g_bold, 26, ImVec2(x0 + S(36), y), Col::Text, "New project");
    y += S(54);

    // ---- editor version ----
    Text(g_bold, 13, ImVec2(x0, y), Col::Text2, "Editor version *");
    const EditorInstall* chosen = m_store.FindInstall(m_newEditor);
    std::string edLabel = chosen ? InstallTitle(*chosen) + "  (" + HostArchLabel() + ", pre-release)" : "No editor installed";
    const ImVec2 edPos(x0, y + S(22));
    if (DropdownButton("##neweditor", edLabel, edPos, ImVec2(S(300), S(34)), !m_store.installs.empty())) ImGui::OpenPopup("new_editor_menu");
    if (BeginMenuPopup("new_editor_menu", ImVec2(edPos.x, edPos.y + S(38)), S(300))) {
        for (const EditorInstall& e : m_store.installs)
            if (MenuItem(InstallTitle(e).c_str(), e.path == m_newEditor)) { m_newEditor = e.path; ImGui::CloseCurrentPopup(); }
        EndMenuPopup();
    }

    // search + kind filter
    const char* kinds[] = { "All", "Built-in", "Samples", "My templates" };
    const float fw = S(130), sw = S(200);
    const float fy = edPos.y;
    if (DropdownButton("##kind", kinds[m_templateKindFilter], ImVec2(x1 - fw, fy), ImVec2(fw, S(34)))) ImGui::OpenPopup("kind_menu");
    if (BeginMenuPopup("kind_menu", ImVec2(x1 - fw, fy + S(38)), fw)) {
        for (int i = 0; i < 4; ++i) if (MenuItem(kinds[i], m_templateKindFilter == i)) { m_templateKindFilter = i; ImGui::CloseCurrentPopup(); }
        EndMenuPopup();
    }
    TextField("##tfilter", m_templateFilterBuf, sizeof(m_templateFilterBuf), ImVec2(x1 - fw - S(8) - sw, fy), ImVec2(sw, S(34)), "Search", Icon::Search, true);

    // ---- template cards ----
    std::vector<int> shown;
    for (int i = 0; i < int(m_templates.size()); ++i) {
        const Template& t = m_templates[size_t(i)];
        const int k = t.kind == Template::Kind::Empty ? 1 : t.kind == Template::Kind::Sample ? 2 : 3;
        if (m_templateKindFilter != 0 && m_templateKindFilter != k) continue;
        if (!Contains(t.name, m_templateFilterBuf) && !Contains(t.description, m_templateFilterBuf)) continue;
        shown.push_back(i);
    }

    const float gridTop = edPos.y + S(34) + S(22);
    const float gap = S(14);
    const float areaW = x1 - x0;
    const int cols = std::max(1, int((areaW + gap) / (S(250) + gap)));
    const float cardW = (areaW - gap * float(cols - 1) - S(10)) / float(cols);
    const float imgH = cardW * 0.52f, labelH = S(40), cardH = imgH + labelH;

    ImGui::SetCursorScreenPos(ImVec2(x0, gridTop));
    ImGui::BeginChild("##cards", ImVec2(areaW, o.y + size.y - gridTop - S(8)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const ImVec2 base = ImGui::GetCursorScreenPos();
    ImDrawList* cdl = ImGui::GetWindowDrawList();
    for (size_t n = 0; n < shown.size(); ++n) {
        const int idx = shown[n];
        const Template& t = m_templates[size_t(idx)];
        const int col = int(n) % cols, row = int(n) / cols;
        const ImVec2 cmin(base.x + (cardW + gap) * float(col), base.y + (cardH + gap) * float(row));
        const ImVec2 cmax(cmin.x + cardW, cmin.y + cardH);
        ImGui::PushID(idx);
        bool hov = false;
        if (Hit("##card", cmin, ImVec2(cardW, cardH), &hov)) { m_selectedTemplate = idx; m_newError.clear(); }
        const bool sel = m_selectedTemplate == idx;
        const ImU32 tint = t.kind == Template::Kind::Empty ? IM_COL32(36, 122, 82, 255) : t.kind == Template::Kind::Sample ? IM_COL32(54, 112, 152, 255) : IM_COL32(128, 100, 58, 255);
        cdl->AddRectFilled(cmin, ImVec2(cmax.x, cmin.y + imgH), tint, S(9), ImDrawFlags_RoundCornersTop);
        cdl->AddRectFilled(ImVec2(cmin.x, cmin.y + imgH), cmax, IM_COL32(44, 44, 44, 255), S(9), ImDrawFlags_RoundCornersBottom);
        if (hov && !sel) cdl->AddRectFilled(cmin, cmax, IM_COL32(255, 255, 255, 14), S(9));
        DrawIcon(cdl, Icon::Cube, ImVec2(cmin.x + cardW * 0.5f, cmin.y + imgH * 0.5f), S(46), IM_COL32(255, 255, 255, 235), 1.8f);
        float cw = 0;
        if (t.kind != Template::Kind::Empty) Chip(cdl, ImVec2(cmin.x + S(10), cmin.y + S(10)), t.kind == Template::Kind::Sample ? "Sample" : "Mine", &cw, IM_COL32(0, 0, 0, 120), IM_COL32(255, 255, 255, 235));
        Text(g_bold, 14, ImVec2(cmin.x + S(14), cmin.y + imgH + (labelH - S(14)) * 0.5f - S(1)), Col::Text, Ellipsize(g_bold, 14, t.name, cardW - S(28)));
        cdl->AddRect(ImVec2(cmin.x + 0.5f, cmin.y + 0.5f), ImVec2(cmax.x - 0.5f, cmax.y - 0.5f), sel ? Col::BlueHover : Col::Border, S(9), 0, sel ? S(2) : 1.0f);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
    }
    const int rowsUsed = shown.empty() ? 0 : (int(shown.size()) + cols - 1) / cols;
    ImGui::SetCursorScreenPos(base);
    ImGui::Dummy(ImVec2(areaW - S(10), (cardH + gap) * float(rowsUsed)));
    ImGui::EndChild();
    if (shown.empty()) DrawEmptyState(ImVec2((x0 + x1) * 0.5f, gridTop + S(120)), Icon::Search, "No matching templates", "Nothing matches that search or filter.", S(340));

    // ---- details panel ----
    const Template& tmpl = m_templates[size_t(std::clamp(m_selectedTemplate, 0, int(m_templates.size()) - 1))];
    const ImU32 tint = tmpl.kind == Template::Kind::Empty ? IM_COL32(36, 122, 82, 255) : tmpl.kind == Template::Kind::Sample ? IM_COL32(54, 112, 152, 255) : IM_COL32(128, 100, 58, 255);
    dl->AddRectFilled(ImVec2(px, o.y), ImVec2(o.x + size.x, o.y + size.y), IM_COL32(26, 26, 26, 255), S(12), ImDrawFlags_RoundCornersRight);
    dl->AddLine(ImVec2(px + 0.5f, o.y), ImVec2(px + 0.5f, o.y + size.y), Col::Border);
    const float headH = S(168);
    dl->AddRectFilled(ImVec2(px + 1, o.y), ImVec2(o.x + size.x, o.y + S(30)), tint, S(12), ImDrawFlags_RoundCornersTopRight);
    dl->AddRectFilledMultiColor(ImVec2(px + 1, o.y + S(20)), ImVec2(o.x + size.x, o.y + headH), tint, tint, IM_COL32(26, 26, 26, 255), IM_COL32(26, 26, 26, 255));
    const float fx = px + S(22), fwid = panelW - S(44);
    Text(g_bold, 20, ImVec2(fx, o.y + S(24)), IM_COL32(255, 255, 255, 255), Ellipsize(g_bold, 20, tmpl.name, fwid));
    DrawWrapped(g_body, 13.5f, ImVec2(fx, o.y + S(56)), IM_COL32(235, 235, 235, 255), tmpl.description, fwid);

    float fy2 = o.y + headH + S(10);
    Text(g_bold, 13, ImVec2(fx, fy2), Col::Text2, "Project name *");
    if (TextField("##newname", m_newName, sizeof(m_newName), ImVec2(fx, fy2 + S(22)), ImVec2(fwid, S(34)), "My Game")) { m_newNameTouched = true; m_newError.clear(); }
    fy2 += S(70);
    Text(g_bold, 13, ImVec2(fx, fy2), Col::Text2, "Location *");
    if (TextField("##newloc", m_newLocation, sizeof(m_newLocation), ImVec2(fx, fy2 + S(22)), ImVec2(fwid - S(40), S(34)), "Choose a folder")) m_newError.clear();
    if (IconButton("##pickloc", Icon::FolderOpen, ImVec2(fx + fwid - S(34), fy2 + S(22)), S(34), 17)) m_pickNewLocation.ShowFolder(m_window, m_newLocation);
    fy2 += S(70);

    // live check of the name, so the error shows before the button is pressed
    std::string problem;
    const bool valid = Store::ValidateProjectName(m_newName, m_newLocation, &problem);
    const std::string shownError = !m_newError.empty() ? m_newError : (m_newName[0] || m_newNameTouched ? (valid ? "" : problem) : "");
    if (!shownError.empty()) fy2 += DrawWrapped(g_body, 13, ImVec2(fx, fy2), Col::Red, shownError, fwid);
    if (!chosen) DrawWrapped(g_body, 13, ImVec2(fx, fy2 + S(4)), Col::Yellow, "No SAGE Editor is installed. Add one in Installs first.", fwid);

    const float by = o.y + size.y - S(22) - S(40);
    if (Button("##create", "Create project", ImVec2(fx, by), ImVec2(fwid, S(40)), ButtonStyle::Primary, valid && chosen != nullptr))
        StartNewProject(tmpl, m_newLocation, m_newName);
}

// =====================================================================================================================
//  Get set up
// =====================================================================================================================
void HubApp::PageSetup(ImVec2 o, ImVec2 size) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pad = S(20);
    const float hx0 = o.x + pad, hx1 = o.x + size.x - pad;
    const float hy0 = o.y + pad;
    const float heroH = std::min(S(300), size.y * 0.42f);
    const float heroW = hx1 - hx0;
    const float leftW = heroW * 0.55f;

    UI::Frame(ImVec2(hx0, hy0), ImVec2(heroW, heroH), Col::Panel, Col::Border, 10);
    const float tx = hx0 + S(34), tw = leftW - S(50);
    Text(g_body, 12.5f, ImVec2(tx, hy0 + S(34)), Col::Text2, "WELCOME TO SAGE HUB");
    float titleDp = 46;
    while (titleDp > 24 && TextSize(g_bold, titleDp, "What will you create first...").x > tw) titleDp -= 2;
    Text(g_bold, titleDp, ImVec2(tx, hy0 + S(62)), Col::Text, "What will you create first...");
    DrawWrapped(g_body, 16, ImVec2(tx, hy0 + S(62) + S(titleDp) * 1.35f + S(8)), Col::Text2,
                "SAGE Hub is your gateway to building and managing your SAGE projects efficiently. Here's how you can get started:", tw);

    // right-hand art: the logo on a flat panel
    const ImVec2 amin(hx0 + leftW, hy0 + S(1)), amax(hx1 - S(1), hy0 + heroH - S(1));
    dl->AddRectFilled(amin, amax, IM_COL32(21, 21, 21, 255), S(10), ImDrawFlags_RoundCornersRight);
    const ImVec2 ac((amin.x + amax.x) * 0.5f, (amin.y + amax.y) * 0.5f);
    const float logoBox = std::min(S(130), heroH * 0.46f);
    if (m_logo) DrawLogo(ImVec2(ac.x - logoBox * 0.5f, ac.y - logoBox * 0.5f - S(18)), logoBox, true);
    const std::string tag = "Sol Advanced Game Engine";
    const ImVec2 tgs = TextSize(g_body, 14, tag);
    Text(g_body, 14, ImVec2(ac.x - tgs.x * 0.5f, ac.y + logoBox * 0.5f + S(2)), Col::Text2, tag);
    float cw = 0;
    const std::string pre = "Pre-release " + LatestVersion();
    const float pw = TextSize(g_bold, 11.5f, pre).x + S(14);
    Chip(dl, ImVec2(ac.x - pw * 0.5f, ac.y + logoBox * 0.5f + S(26)), pre, &cw);

    // ---- setup guide ----
    const float gy = hy0 + heroH + S(16);
    const float guideH = std::min(S(250), o.y + size.y - gy - S(70));
    if (guideH < S(150)) return;
    const float gw = heroW, leftCol = S(240);
    UI::Frame(ImVec2(hx0, gy), ImVec2(gw, guideH), Col::Panel, Col::Border, 10);
    dl->AddRectFilled(ImVec2(hx0 + 1, gy + 1), ImVec2(hx0 + leftCol, gy + guideH - 1), IM_COL32(38, 38, 38, 255), S(10), ImDrawFlags_RoundCornersLeft);

    const bool haveEditor = !m_store.installs.empty();
    if (!m_setupStepChosen) m_setupStep = haveEditor ? 1 : 0;
    Text(g_bold, 17, ImVec2(hx0 + S(24), gy + S(24)), Col::Text, "Setup guide");
    const char* steps[] = { "Install the latest SAGE Editor", "Create your first project" };
    for (int i = 0; i < 2; ++i) {
        const float sy = gy + S(66) + float(i) * S(38);
        bool hov = false;
        if (Hit(i == 0 ? "##step0" : "##step1", ImVec2(hx0 + S(10), sy - S(8)), ImVec2(leftCol - S(20), S(32)), &hov)) { m_setupStep = i; m_setupStepChosen = true; }
        const ImVec2 cc(hx0 + S(32), sy + S(8));
        const bool done = i == 0 && haveEditor;
        if (done) { dl->AddCircleFilled(cc, S(9), Col::Green); DrawIcon(dl, Icon::Check, cc, S(11), IM_COL32(255, 255, 255, 255), 1.8f); }
        else {
            dl->AddCircleFilled(cc, S(9), m_setupStep == i || i == (haveEditor ? 1 : 0) ? Col::Blue : IM_COL32(38, 38, 38, 255));
            if (!(m_setupStep == i || i == (haveEditor ? 1 : 0))) dl->AddCircle(cc, S(9), Col::Outline);
            const std::string num = std::to_string(i + 1);
            TextCentered(g_bold, 11, ImVec2(cc.x - S(9), cc.y - S(9)), ImVec2(cc.x + S(9), cc.y + S(9)), IM_COL32(255, 255, 255, 255), num);
        }
        Text(m_setupStep == i ? g_bold : g_body, 14, ImVec2(hx0 + S(52), sy), m_setupStep == i ? Col::Text : Col::Text2, steps[i]);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    const float cx = hx0 + leftCol + S(30), cwid = gw - leftCol - S(60);
    float cy = gy + S(28);
    if (m_setupStep == 0) {
        Text(g_bold, 18, ImVec2(cx, cy), Col::Text, "Install the latest SAGE Editor");
        cy += S(40);
        if (haveEditor) {
            const EditorInstall* e = m_store.DefaultInstall();
            cy += DrawWrapped(g_body, 14.5f, ImVec2(cx, cy), Col::Text2, "The SAGE Editor " + (e && !e->version.empty() ? e->version + " " : std::string()) + "is installed and ready to use.", cwid) + S(14);
        } else {
            cy += DrawWrapped(g_body, 14.5f, ImVec2(cx, cy), Col::Text2,
                "SAGE Hub could not find a SAGE Editor on this computer. Locate the editor you built (the MyEngine program, or SAGE.app on a Mac) and the Hub will use it to open your projects.", cwid) + S(16);
            const float bw = ButtonWidth("Locate editor", 16);
            if (Button("##setup_locate", "Locate editor", ImVec2(cx, cy), ImVec2(bw, S(34)), ButtonStyle::Primary)) LocateEditor();
        }
    } else {
        Text(g_bold, 18, ImVec2(cx, cy), Col::Text, "Create your first project");
        cy += S(40);
        cy += DrawWrapped(g_body, 14.5f, ImVec2(cx, cy), Col::Text2, haveEditor ? "The SAGE Editor is installed and you're ready to start your first project." : "Install the SAGE Editor first, then come back to start your first project.", cwid) + S(8);
        if (haveEditor) cy += DrawWrapped(g_body, 14.5f, ImVec2(cx, cy), Col::Text2, "This makes an empty project and opens it straight in the editor.", cwid) + S(16);
        const float bw = ButtonWidth("Start project", 16);
        if (Button("##setup_start", "Start project", ImVec2(cx, cy), ImVec2(bw, S(34)), ButtonStyle::Primary, haveEditor)) {
            const std::string parent = m_store.ProjectsFolder();
            const std::vector<Template> all = m_store.Templates();
            m_newEditor = m_store.DefaultInstall() ? m_store.DefaultInstall()->path : "";
            StartNewProject(all.front(), parent, UniqueProjectName("My First Game", parent));
            if (!m_newError.empty()) ShowMessage("Cannot create project", m_newError);
        }
    }

    const float sw = ButtonWidth("Skip setup", 16);
    if (Button("##skip", "Skip setup", ImVec2(o.x + (size.x - sw) * 0.5f, o.y + size.y - S(52)), ImVec2(sw, S(32)), ButtonStyle::Outline)) {
        m_store.settings.setupDone = true;
        m_store.Save();
        Go(Page::Projects);
    }
}

// =====================================================================================================================
//  Dialogs
// =====================================================================================================================
bool HubApp::BeginModal(const char* id, float wDp, float hDp, ImVec2* origin, ImVec2* size) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 sz(std::min(S(wDp), vp->Size.x - S(30)), std::min(S(hDp), vp->Size.y - S(30)));
    ImGui::SetNextWindowSize(sz);
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(12));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(Col::Panel));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(IM_COL32(64, 64, 64, 255)));
    const bool open = ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!open) { ImGui::PopStyleColor(2); ImGui::PopStyleVar(3); return false; }
    *origin = ImGui::GetWindowPos();
    *size = ImGui::GetWindowSize();
    return true;
}

void HubApp::EndModal() {
    ImGui::EndPopup();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
}

void HubApp::DrawModals() {
    if (m_modal == Modal::None) return;
    const char* id = "##modal";
    if (m_modalJustOpened) {
        if (m_modal == Modal::Preferences) CopyTo(m_prefsFolder, sizeof(m_prefsFolder), m_store.ProjectsFolder());
        ImGui::OpenPopup(id);
        m_modalJustOpened = false;
    }
    switch (m_modal) {
    case Modal::InstallEditor: ModalInstallEditor(); break;
    case Modal::Preferences:   ModalPreferences(); break;
    case Modal::NewTemplate:   ModalNewTemplate(); break;
    case Modal::Message:       ModalMessage(); break;
    case Modal::Confirm:       ModalConfirm(); break;
    case Modal::TextEdit:      ModalTextEdit(); break;
    case Modal::Tags:          ModalTags(); break;
    default: break;
    }
}

void HubApp::ModalInstallEditor() {
    ImVec2 o, size;
    if (!BeginModal("##modal", 680, 470, &o, &size)) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);

    Text(g_bold, 20, ImVec2(o.x + S(28), o.y + S(24)), Col::Text, "Install SAGE Editor");
    if (IconButton("##x", Icon::Close, ImVec2(o.x + size.x - S(56), o.y + S(18)), S(34), 17)) close = true;

    const char* tabs[] = { "Official releases", "Pre-releases", "Archive" };
    float tx = o.x + S(28);
    const float ty = o.y + S(72);
    for (int i = 0; i < 3; ++i) {
        const float tw = TextSize(g_bold, 14, tabs[i]).x;
        bool hov = false;
        if (Hit((std::string("##dt") + tabs[i]).c_str(), ImVec2(tx - S(6), ty), ImVec2(tw + S(12), S(34)), &hov)) m_installDialogTab = i;
        Text(g_bold, 14, ImVec2(tx, ty + S(5)), m_installDialogTab == i ? Col::Text : (hov ? Col::Text2 : Col::Text3), tabs[i]);
        if (m_installDialogTab == i) dl->AddRectFilled(ImVec2(tx - S(2), ty + S(32)), ImVec2(tx + tw + S(2), ty + S(34)), Col::Blue);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        tx += tw + S(34);
    }
    dl->AddLine(ImVec2(o.x + S(28), ty + S(33.5f)), ImVec2(o.x + size.x - S(28), ty + S(33.5f)), Col::Line);

    const float by = ty + S(56);
    const float cxm = o.x + size.x * 0.5f;
    if (m_installDialogTab == 1) {
        Text(g_bold, 12, ImVec2(o.x + S(28), by), Col::Text3, "SAGE 0");
        const float cy = by + S(26), cw = size.x - S(56), chh = S(80);
        UI::Frame(ImVec2(o.x + S(28), cy), ImVec2(cw, chh), Col::Panel, Col::Border, 10);
        const ImVec2 ic(o.x + S(46), cy + (chh - S(42)) * 0.5f);
        dl->AddRectFilled(ic, ImVec2(ic.x + S(42), ic.y + S(42)), IM_COL32(32, 32, 32, 255), S(9));
        if (m_logo) DrawLogo(ImVec2(ic.x + S(3), ic.y + S(3)), S(36), true); else DrawIcon(dl, Icon::Cube, ImVec2(ic.x + S(21), ic.y + S(21)), S(22), Col::Text2);
        const std::string title = "SAGE " + LatestVersion();
        const ImVec2 ts = TextSize(g_bold, 16, title);
        Text(g_bold, 16, ImVec2(ic.x + S(58), cy + S(18)), Col::Text, title);
        float cwid = 0, ccx = ic.x + S(58) + ts.x + S(10);
        Chip(dl, ImVec2(ccx, cy + S(20)), HostArchLabel(), &cwid); ccx += cwid + S(6);
        Chip(dl, ImVec2(ccx, cy + S(20)), "Pre-release", &cwid);
        Text(g_body, 13, ImVec2(ic.x + S(58), cy + S(46)), Col::Text3, "The first pre-release of the SAGE Editor");

        bool installed = false;
        for (const EditorInstall& e : m_store.installs) if (e.version == LatestVersion()) installed = true;
        const float bw = std::max(ButtonWidth("Locate", 18), ButtonWidth("Installed", 18));
        if (installed) TextCentered(g_bold, 14, ImVec2(o.x + S(28) + cw - S(18) - bw, cy), ImVec2(o.x + S(28) + cw - S(18), cy + chh), Col::Text3, "Installed");
        else if (Button("##dlg_locate", "Locate", ImVec2(o.x + S(28) + cw - S(18) - bw, cy + (chh - S(34)) * 0.5f), ImVec2(bw, S(34)), ButtonStyle::Primary)) { LocateEditor(); close = true; }

        DrawWrapped(g_body, 13.5f, ImVec2(o.x + S(28), cy + chh + S(18)), Col::Text3,
                    "Downloads are not available yet. Build the editor from Editor/CMakeLists.txt, then press Locate and pick the MyEngine program (or SAGE.app on a Mac).", cw);
    } else if (m_installDialogTab == 0) {
        DrawEmptyState(ImVec2(cxm, by + S(110)), Icon::Stack, "No official releases yet", "SAGE is in pre-release. Open the Pre-releases tab to see the current build.", S(400));
    } else {
        DrawEmptyState(ImVec2(cxm, by + S(110)), Icon::Stack, "Archive is empty", "Older SAGE builds will be listed here once there are some.", S(400));
    }

    dl->AddLine(ImVec2(o.x + 1, o.y + size.y - S(68)), ImVec2(o.x + size.x - 1, o.y + size.y - S(68)), Col::Line);
    const float cb = ButtonWidth("Cancel", 18);
    if (Button("##dlg_cancel", "Cancel", ImVec2(o.x + size.x - S(28) - cb, o.y + size.y - S(52)), ImVec2(cb, S(34)), ButtonStyle::Outline)) close = true;

    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

void HubApp::ModalPreferences() {
    ImVec2 o, size;
    if (!BeginModal("##modal", 560, 400, &o, &size)) return;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const float x = o.x + S(28), w = size.x - S(56);
    Text(g_bold, 20, ImVec2(x, o.y + S(24)), Col::Text, "Preferences");
    if (IconButton("##x", Icon::Close, ImVec2(o.x + size.x - S(56), o.y + S(18)), S(34), 17)) close = true;

    float y = o.y + S(74);
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, "Default editor");
    const EditorInstall* def = m_store.DefaultInstall();
    if (DropdownButton("##defed", def ? InstallTitle(*def) : "No editor installed", ImVec2(x, y + S(22)), ImVec2(w, S(34)), !m_store.installs.empty())) ImGui::OpenPopup("def_menu");
    if (BeginMenuPopup("def_menu", ImVec2(x, y + S(60)), w)) {
        for (const EditorInstall& e : m_store.installs)
            if (MenuItem(InstallTitle(e).c_str(), def && def->path == e.path)) { m_store.settings.defaultEditor = e.path; m_store.Save(); ImGui::CloseCurrentPopup(); }
        EndMenuPopup();
    }
    y += S(76);
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, "New projects go in");
    if (TextField("##pfolder", m_prefsFolder, sizeof(m_prefsFolder), ImVec2(x, y + S(22)), ImVec2(w - S(40), S(34)), "Folder")) { m_store.settings.projectsFolder = m_prefsFolder; m_store.Save(); }
    if (IconButton("##pickpf", Icon::FolderOpen, ImVec2(x + w - S(34), y + S(22)), S(34), 17)) m_pickPrefsFolder.ShowFolder(m_window, m_prefsFolder);
    y += S(80);
    bool quit = m_store.settings.quitOnLaunch;
    if (Checkbox("##quit", "Close the Hub after a project opens", ImVec2(x, y), &quit)) { m_store.settings.quitOnLaunch = quit; m_store.Save(); }
    y += S(40);
    Text(g_body, 13, ImVec2(x, y), Col::Text3, "SAGE Hub " + LatestVersion() + "  -  pre-release");

    const float bw = ButtonWidth("Done", 22);
    if (Button("##done", "Done", ImVec2(o.x + size.x - S(28) - bw, o.y + size.y - S(54)), ImVec2(bw, S(34)), ButtonStyle::Primary)) close = true;
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

void HubApp::ModalNewTemplate() {
    ImVec2 o, size;
    if (!BeginModal("##modal", 540, 430, &o, &size)) return;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const float x = o.x + S(28), w = size.x - S(56);
    Text(g_bold, 20, ImVec2(x, o.y + S(24)), Col::Text, "New template");
    if (IconButton("##x", Icon::Close, ImVec2(o.x + size.x - S(56), o.y + S(18)), S(34), 17)) close = true;

    float y = o.y + S(74);
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, "Made from project");
    std::string current = "Choose a project";
    for (const ProjectRow& p : m_store.projects) if (p.path == m_tmplProject) current = p.name;
    if (DropdownButton("##tproj", current, ImVec2(x, y + S(22)), ImVec2(w, S(34)))) ImGui::OpenPopup("tproj_menu");
    if (BeginMenuPopup("tproj_menu", ImVec2(x, y + S(60)), w)) {
        for (const ProjectRow& p : m_store.projects)
            if (MenuItem(p.name.c_str(), p.path == m_tmplProject, p.exists)) { m_tmplProject = p.path; ImGui::CloseCurrentPopup(); }
        EndMenuPopup();
    }
    y += S(76);
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, "Template name");
    TextField("##tname", m_tmplName, sizeof(m_tmplName), ImVec2(x, y + S(22)), ImVec2(w, S(34)), "My platformer setup");
    y += S(76);
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, "Description (optional)");
    TextField("##tdesc", m_tmplDesc, sizeof(m_tmplDesc), ImVec2(x, y + S(22)), ImVec2(w, S(34)), "What it is good for");
    y += S(70);
    if (!m_tmplError.empty()) DrawWrapped(g_body, 13, ImVec2(x, y), Col::Red, m_tmplError, w);

    const float cb = ButtonWidth("Cancel", 18), cr = ButtonWidth("Create template", 18);
    const float by = o.y + size.y - S(54);
    if (Button("##create", "Create template", ImVec2(o.x + size.x - S(28) - cr, by), ImVec2(cr, S(34)), ButtonStyle::Primary, m_tmplName[0] != 0 && !m_tmplProject.empty())) {
        std::string err;
        if (m_store.CreateTemplate(m_tmplProject, m_tmplName, m_tmplDesc, &err)) { Notify("Template created"); close = true; }
        else m_tmplError = err;
    }
    if (Button("##cancel", "Cancel", ImVec2(o.x + size.x - S(28) - cr - S(8) - cb, by), ImVec2(cb, S(34)), ButtonStyle::Outline)) close = true;
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

void HubApp::ModalMessage() {
    const float w = 460;
    const float textH = WrappedHeight(g_body, 14, m_msgText, S(w - 56));
    ImVec2 o, size;
    if (!BeginModal("##modal", w, (textH / g_scale) + 150, &o, &size)) return;
    Text(g_bold, 19, ImVec2(o.x + S(28), o.y + S(24)), Col::Text, m_msgTitle);
    DrawWrapped(g_body, 14, ImVec2(o.x + S(28), o.y + S(62)), Col::Text2, m_msgText, size.x - S(56));
    const float bw = ButtonWidth("OK", 26);
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Enter);
    if (Button("##ok", "OK", ImVec2(o.x + size.x - S(28) - bw, o.y + size.y - S(54)), ImVec2(bw, S(34)), ButtonStyle::Primary)) close = true;
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

void HubApp::ModalConfirm() {
    const float w = 460;
    const float textH = WrappedHeight(g_body, 14, m_msgText, S(w - 56));
    ImVec2 o, size;
    if (!BeginModal("##modal", w, (textH / g_scale) + 150, &o, &size)) return;
    Text(g_bold, 19, ImVec2(o.x + S(28), o.y + S(24)), Col::Text, m_msgTitle);
    DrawWrapped(g_body, 14, ImVec2(o.x + S(28), o.y + S(62)), Col::Text2, m_msgText, size.x - S(56));
    const float bw = ButtonWidth(m_confirmOk, 20), cw = ButtonWidth("Cancel", 20);
    const float by = o.y + size.y - S(54);
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    std::function<void()> run;
    if (Button("##yes", m_confirmOk, ImVec2(o.x + size.x - S(28) - bw, by), ImVec2(bw, S(34)), ButtonStyle::Primary)) { run = m_confirmAction; close = true; }
    if (Button("##no", "Cancel", ImVec2(o.x + size.x - S(28) - bw - S(8) - cw, by), ImVec2(cw, S(34)), ButtonStyle::Outline)) close = true;
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
    if (run) run();
}

void HubApp::ModalTextEdit() {
    const bool name = m_editKind == EditKind::DisplayName;
    ImVec2 o, size;
    if (!BeginModal("##modal", 520, name ? 250 : 290, &o, &size)) return;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const float x = o.x + S(28), w = size.x - S(56);
    Text(g_bold, 20, ImVec2(x, o.y + S(24)), Col::Text, name ? "Set project display name" : "Command line arguments");
    if (IconButton("##x", Icon::Close, ImVec2(o.x + size.x - S(56), o.y + S(18)), S(34), 17)) close = true;
    float y = o.y + S(70);
    if (!name) {
        y += DrawWrapped(g_body, 13, ImVec2(x, y), Col::Text2,
                         "Added after --project when the editor starts this project. Use quotes around values with spaces.", w) + S(10);
    } else {
        y += DrawWrapped(g_body, 13, ImVec2(x, y), Col::Text2, "Only changes how the project is listed in the Hub. Leave it empty to use the project's own name.", w) + S(10);
    }
    TextField("##editfield", m_editBuf, sizeof(m_editBuf), ImVec2(x, y), ImVec2(w, S(34)), name ? "Display name" : "--example-flag value");
    const float cb = ButtonWidth("Cancel", 18), sb = ButtonWidth("Save", 22);
    const float by = o.y + size.y - S(54);
    bool save = ImGui::IsKeyPressed(ImGuiKey_Enter) && ImGui::IsPopupOpen("##modal");
    if (Button("##save", "Save", ImVec2(o.x + size.x - S(28) - sb, by), ImVec2(sb, S(34)), ButtonStyle::Primary)) save = true;
    if (Button("##cancel", "Cancel", ImVec2(o.x + size.x - S(28) - sb - S(8) - cb, by), ImVec2(cb, S(34)), ButtonStyle::Outline)) close = true;
    if (save) {
        std::string v = m_editBuf;
        while (!v.empty() && v.back() == ' ') v.pop_back();
        while (!v.empty() && v.front() == ' ') v.erase(v.begin());
        if (name) m_store.SetDisplayName(m_editProject, v); else m_store.SetCommandLine(m_editProject, v);
        close = true;
    }
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

void HubApp::ModalTags() {
    ImVec2 o, size;
    if (!BeginModal("##modal", 520, 360, &o, &size)) return;
    bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const float x = o.x + S(28), w = size.x - S(56);
    Text(g_bold, 20, ImVec2(x, o.y + S(24)), Col::Text, "Manage tags");
    if (IconButton("##x", Icon::Close, ImVec2(o.x + size.x - S(56), o.y + S(18)), S(34), 17)) close = true;

    float y = o.y + S(72);
    const float addW = ButtonWidth("Add", 18);
    TextField("##tagfield", m_tagBuf, sizeof(m_tagBuf), ImVec2(x, y), ImVec2(w - addW - S(8), S(34)), "New tag");
    bool add = ImGui::IsKeyPressed(ImGuiKey_Enter) && m_tagBuf[0] != 0;
    if (Button("##addtag", "Add", ImVec2(x + w - addW, y), ImVec2(addW, S(34)), ButtonStyle::Outline, m_tagBuf[0] != 0)) add = true;
    if (add) {
        std::string t = m_tagBuf;
        while (!t.empty() && t.back() == ' ') t.pop_back();
        while (!t.empty() && t.front() == ' ') t.erase(t.begin());
        if (!t.empty() && !HasValue(m_editTags, t)) m_editTags.push_back(t);
        m_tagBuf[0] = 0;
    }
    y += S(54);

    // the tags on this project: click one to take it off
    Text(g_bold, 13, ImVec2(x, y), Col::Text2, m_editTags.empty() ? "No tags yet" : "Click a tag to remove it");
    y += S(28);
    float cx = x, cy = y;
    for (size_t i = 0; i < m_editTags.size(); ++i) {
        const float cw = TextSize(g_bold, 11.5f, m_editTags[i]).x + S(14);
        if (cx + cw > x + w) { cx = x; cy += S(28); }
        bool hov = false;
        if (Hit(("##tag" + std::to_string(i)).c_str(), ImVec2(cx, cy), ImVec2(cw, S(20)), &hov)) { m_editTags.erase(m_editTags.begin() + long(i)); break; }
        float used = 0;
        Chip(ImGui::GetWindowDrawList(), ImVec2(cx, cy), m_editTags[i], &used, hov ? IM_COL32(90, 50, 50, 255) : Col::Chip);
        if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        cx += used + S(6);
    }

    // tags already used on other projects, offered as shortcuts
    std::vector<std::string> others;
    for (const std::string& t : m_store.AllTags()) if (!HasValue(m_editTags, t)) others.push_back(t);
    if (!others.empty()) {
        float oy = o.y + size.y - S(54) - S(60);
        Text(g_bold, 13, ImVec2(x, oy), Col::Text2, "Used elsewhere");
        oy += S(24);
        float ox = x;
        for (size_t i = 0; i < others.size() && i < 8; ++i) {
            const float cw = TextSize(g_bold, 11.5f, others[i]).x + S(14);
            if (ox + cw > x + w) break;
            bool hov = false;
            if (Hit(("##other" + std::to_string(i)).c_str(), ImVec2(ox, oy), ImVec2(cw, S(20)), &hov)) { m_editTags.push_back(others[i]); break; }
            float used = 0;
            Chip(ImGui::GetWindowDrawList(), ImVec2(ox, oy), others[i], &used, hov ? IM_COL32(70, 70, 70, 255) : IM_COL32(44, 44, 44, 255));
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ox += used + S(6);
        }
    }

    const float cb = ButtonWidth("Cancel", 18), sb = ButtonWidth("Save", 22);
    const float by = o.y + size.y - S(54);
    if (Button("##save", "Save", ImVec2(o.x + size.x - S(28) - sb, by), ImVec2(sb, S(34)), ButtonStyle::Primary)) { m_store.SetTags(m_editProject, m_editTags); close = true; }
    if (Button("##cancel", "Cancel", ImVec2(o.x + size.x - S(28) - sb - S(8) - cb, by), ImVec2(cb, S(34)), ButtonStyle::Outline)) close = true;
    if (close) { ImGui::CloseCurrentPopup(); m_modal = Modal::None; }
    EndModal();
}

} // namespace Hub
