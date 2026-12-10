#pragma once

#include "Store.h"
#include "Theme.h"

#include "imgui.h"

#include <functional>
#include <string>
#include <vector>

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;

namespace Hub {

class HubApp {
public:
    bool Init(SDL_Window* window, SDL_Renderer* renderer);
    void Shutdown();
    void Frame();                       // builds the UI for one frame
    bool WantsQuit() const { return m_quit; }

    // Dev / test helpers: jump to a screen, used by `--page` on the command line.
    void ShowPage(const std::string& name);
    void OpenProjectNow(const std::string& folder) { OpenProject(folder); }   // `--open <folder>`

private:
    enum class Page { Setup, Projects, Templates, Installs, NewProject };
    enum class Modal { None, InstallEditor, Preferences, NewTemplate, Message, Confirm, TextEdit, Tags };
    enum class EditKind { DisplayName, CommandLine };

    struct Toast { std::string text; bool error = false; double until = 0; };
    struct Banner { std::string bold, text, action; };

    // ---- chrome ----
    void DrawTopBar(float width);
    void DrawBanner(float y, float width);
    void DrawSidebar(ImVec2 pos);
    void DrawToasts(float width, float height);
    std::vector<Banner> Banners() const;

    // ---- pages (all draw inside the main panel; 'origin' is its top-left corner in pixels) ----
    void PageSetup(ImVec2 origin, ImVec2 size);
    void PageProjects(ImVec2 origin, ImVec2 size);
    void PageTemplates(ImVec2 origin, ImVec2 size);
    void PageInstalls(ImVec2 origin, ImVec2 size);
    void PageNewProject(ImVec2 origin, ImVec2 size);

    // ---- dialogs ----
    void DrawModals();
    void ModalInstallEditor();
    void ModalPreferences();
    void ModalNewTemplate();
    void ModalMessage();
    void ModalConfirm();
    void ModalTextEdit();
    void ModalTags();
    bool BeginModal(const char* id, float wDp, float hDp, ImVec2* origin, ImVec2* size);
    void EndModal();
    void OpenModal(Modal m);

    // ---- actions ----
    void Go(Page page);
    void OpenProject(const std::string& path);
    void StartNewProject(const Template& tmpl, const std::string& location, const std::string& name);
    void BeginNewProject(int templateIndex = 0);
    void LocateEditor();
    void PollPickers();
    void Notify(const std::string& text, bool error = false);
    void ShowMessage(const std::string& title, const std::string& text);
    void Confirm(const std::string& title, const std::string& text, const std::string& okLabel, std::function<void()> onOk);
    std::string UniqueProjectName(const std::string& base, const std::string& parent) const;
    bool SetupVisible() const;

    // ---- shared bits ----
    void DrawEmptyState(ImVec2 center, UI::Icon icon, const std::string& title, const std::string& text, float maxWidth);
    void DrawLogo(ImVec2 pos, float box, bool editorLogo = false);   // the Hub's own logo, or the editor's

    SDL_Window*   m_window = nullptr;
    SDL_Renderer* m_renderer = nullptr;
    SDL_Texture*  m_logo = nullptr;
    int           m_logoW = 0, m_logoH = 0;
    SDL_Texture*  m_editorLogo = nullptr;     // shown wherever the page is about the editor (installs, setup)
    int           m_editorLogoW = 0, m_editorLogoH = 0;
    Store         m_store;
    bool          m_quit = false;
    double        m_quitAt = 0;
    double        m_time = 0;

    Page  m_page = Page::Projects;
    Page  m_backPage = Page::Projects;
    Modal m_modal = Modal::None;
    bool  m_modalJustOpened = false;
    std::vector<Toast> m_toasts;

    // banners
    bool   m_bannersHidden = false;
    int    m_bannerIndex = 0;
    double m_bannerSince = 0;

    // pickers
    PathPick m_pickAddProject, m_pickLocate, m_pickNewLocation, m_pickPrefsFolder;

    // projects page
    char        m_projectSearch[128] = {};
    int         m_sortKey = 0;         // 0 modified, 1 name
    bool        m_sortAscending = false;
    std::string m_editorFilter;        // install path, empty = all
    std::string m_menuProject;         // project the open row menu belongs to
    std::vector<std::string> m_platformFilter;   // empty = all platforms
    std::vector<std::string> m_tagFilter;        // empty = all tags

    // per-project dialogs (display name, command line, tags)
    EditKind    m_editKind = EditKind::DisplayName;
    std::string m_editProject;
    char        m_editBuf[512] = {};
    std::vector<std::string> m_editTags;
    char        m_tagBuf[64] = {};

    // installs page
    char m_installSearch[128] = {};
    int  m_installTab = 0;             // 0 all, 1 official, 2 pre-releases
    std::string m_menuInstall;

    // templates page
    char m_templateSearch[128] = {};
    std::string m_menuTemplate;

    // new project page
    std::vector<Template> m_templates;
    int         m_selectedTemplate = 0;
    char        m_templateFilterBuf[128] = {};
    int         m_templateKindFilter = 0;     // 0 all, 1 built-in, 2 samples, 3 mine
    char        m_newName[160] = {};
    char        m_newLocation[1024] = {};
    std::string m_newEditor;
    std::string m_newError;
    bool        m_newNameTouched = false;

    // install dialog / prefs / template dialog
    int         m_installDialogTab = 1;
    char        m_tmplName[128] = {};
    char        m_tmplDesc[256] = {};
    std::string m_tmplProject;
    std::string m_tmplError;
    char        m_prefsFolder[1024] = {};

    // message / confirm
    std::string m_msgTitle, m_msgText;
    std::string m_confirmOk;
    std::function<void()> m_confirmAction;

    // setup page
    int m_setupStep = 0;
    bool m_setupStepChosen = false;
};

} // namespace Hub
