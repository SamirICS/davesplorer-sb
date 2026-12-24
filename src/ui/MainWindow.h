// One frame of interface: host window with menu bar and dockspace, the
// Navigation pane, one dockable window per open location, the dialogs, and
// the global shortcuts.
#pragma once

#include "app/AppState.h"
#include "app/Layout.h"
#include "ui/UiState.h"

#include "imgui.h"
#include "imgui_internal.h"

#include <string>
#include <vector>

namespace ui
{

// Names the tests and the docking layout refer to.
inline constexpr const char* kHostWindow = "Davesplorer";
inline constexpr const char* kNavWindow  = "Navigation";

// A view window is titled after its folder; the "###view<id>" suffix keeps
// its identity (dock position, tests) stable as the title changes.
std::string ViewWindowName(const app::AppState& state, const app::Tab& tab);
inline ImGuiID ViewWindowId(int tabId) { return ImHashStr(("###view" + std::to_string(tabId)).c_str()); }

void DrawFrame(app::AppState& state, UiState& ui);

// Opens a location in a new view, focused, docked beside the active view
// (or into dockNode when given). Returns the new tab's index.
int OpenView(app::AppState& state, UiState& ui, const std::string& path, ImGuiID dockNode = 0);

// Takes a view to another folder, showing any error. A locked view keeps
// its folder: the other one opens in a new view beside it instead, after
// every window has been drawn, so the caller's tab reference stays good.
// select names the entry to select there once it is listed.
void NavigateView(UiState& ui, app::Tab& tab, const std::string& path, const std::string& select = {});
// Back, Forward and Up the same way.
void ViewBack(UiState& ui, app::Tab& tab);
void ViewForward(UiState& ui, app::Tab& tab);
void ViewUp(UiState& ui, app::Tab& tab);

// Asks for a new view split off the given tab's dock node next frame.
void RequestSplitView(UiState& ui, int tabId, ImGuiDir dir);

// A file view window is titled after its file, with the same stable-id
// scheme as folder views.
std::string FileViewWindowName(const app::AppState& state, const app::FileView& view);
inline ImGuiID FileViewWindowId(int id) { return ImHashStr(("###file" + std::to_string(id)).c_str()); }

// Opens (or focuses) the built-in viewer on a file, docked beside the
// active folder view. Returns the index into state.fileViews.
int  OpenFileView(app::AppState& state, UiState& ui, const std::string& path);
void CloseFileView(app::AppState& state, UiState& ui, int id);
// Makes the viewer's dock node a file view asked for; DockBuilder work, so
// it runs before DockSpace() in the frame.
void HandleViewerSplit(app::AppState& state, UiState& ui);
// Brings the active folder view to a file: its folder, with it selected.
void ShowInFolderView(app::AppState& state, UiState& ui, const std::string& path);
// The bodies of a PDF's, a Markdown file's and a text file's views, inside
// their Begin/End.
void DrawPdfFile(app::AppState& state, UiState& ui, app::FileView& view, FileViewUi& v);
void DrawMarkdownFile(app::AppState& state, UiState& ui, app::FileView& view, FileViewUi& v);
void DrawTextFile(app::AppState& state, UiState& ui, app::FileView& view, FileViewUi& v);
// What a PDF, Markdown or text view holds, for the tests to check.
struct PdfViewInfo
{
    int         pages = 0;
    int         currentPage = 0;
    int         texturesReady = 0;
    int         hits = 0;
    bool        needsPassword = false;
    std::string error;
};
PdfViewInfo DescribePdfView(const FileViewUi& v);
struct MarkdownViewInfo
{
    size_t      blocks = 0;
    size_t      hits = 0;
    size_t      history = 0;
    std::string error;
};
MarkdownViewInfo DescribeMarkdownView(const FileViewUi& v);
struct TextViewInfo
{
    size_t      lines = 0;
    size_t      hits = 0;
    std::string selected;
    std::string encoding;
    std::string error;
};
TextViewInfo DescribeTextView(const FileViewUi& v);

// The Programs window: every program under a folder, by project. Titled
// after the folder, with the same stable-id scheme as the other windows.
std::string ProgramsWindowName(const app::AppState& state, const app::ProgramsView& view);
inline ImGuiID ProgramsWindowId(int id) { return ImHashStr(("###programs" + std::to_string(id)).c_str()); }
// Opens (or focuses) one on root, docked beside the active folder view.
int  OpenProgramsView(app::AppState& state, UiState& ui, const std::string& root);
void CloseProgramsView(app::AppState& state, UiState& ui, int id);
// Returns true when the user closed it.
bool DrawProgramsView(app::AppState& state, UiState& ui, int index);

// Saved layouts. Capture reads the dockspace's current tree; Apply replaces
// every view with the layout's and rebuilds the tree, so it must run before
// DockSpace() in the frame. Both are what File > Save layout / Open layout
// do once the file is chosen.
app::Layout CaptureLayout(const app::AppState& state, const UiState& ui);
void ApplyLayout(app::AppState& state, UiState& ui, const app::Layout& layout, ImVec2 size);
// Opens or saves whatever the file dialog (or Recent layouts) asked for,
// and reopens last run's session.
void HandleLayoutRequests(app::AppState& state, UiState& ui, ImVec2 size);
// About once a second (or now, with force): writes the session file when
// the views or splits changed since it was last written, so the next start
// can reopen them however this run ends. Returns true when it wrote.
bool SaveSessionIfChanged(app::AppState& state, UiState& ui, bool force);

// Requests used by more than one pane.
void RequestDialog(UiState& ui, Dialog which, const std::string& title = {});
void ShowError(UiState& ui, const std::string& message);
// A move asks first; fromCut empties the clipboard once it is done.
void StartMove(app::AppState& state, UiState& ui, const std::vector<std::string>& sources,
               const std::string& dest, bool fromCut);
// Ctrl+V: a copy pastes at once, a cut asks before moving.
void StartPaste(app::AppState& state, UiState& ui, app::Tab& tab);
// Asks before undoing state.undoHistory[index].
void StartUndo(app::AppState& state, UiState& ui, size_t index);
// Edit > Undo and the history beneath it, for the menu bar and context menu.
void DrawUndoMenuItems(app::AppState& state, UiState& ui);

// Extracting archives. Choose asks for the folder first.
enum class ExtractTarget
{
    Here,
    OwnFolder,
    Choose,
};
void StartExtract(const app::Settings& settings, UiState& ui, const std::vector<std::string>& archives, ExtractTarget target);
// 'Extract to "name/"', or its wording for several archives.
std::string ExtractToFolderLabel(const std::vector<std::string>& archives);
// Once a frame: starts what the folder dialog chose, and records what
// finished.
void TickExtract(app::AppState& state, UiState& ui);
// The double-click question and the extraction window, with the dialogs.
void DrawExtractDialogs(app::AppState& state, UiState& ui);

// Vertical tabs, for every window that can sit in a pane with folder
// views: PaneBegin in place of ImGui::Begin(), the tab column and body
// after it (true when a body was begun), and PaneEnd in place of
// ImGui::End().
// The requests the columns made, and the new views locked views sent
// folders to, are carried out after all windows.
bool PaneBegin(const app::AppState& state, const char* name, bool* open, ImGuiWindowFlags flags);
bool PaneAfterBegin(app::AppState& state, UiState& ui, bool visible, bool wantFront);
void PaneEnd(bool body);
void HandlePaneRequests(app::AppState& state, UiState& ui);
// Horizontal tabs as tall, and in as large a type, as the vertical ones.
// A dock node's tab bar takes its size from the font and frame padding in
// force when DockSpace() runs, and a docked window leaves room for it by
// those in force at its Begin(), so both calls go between these two (which
// PaneBegin does for its window). Pass the window's name for a Begin().
bool PushTabBarSize(const app::AppState& state, const char* window = nullptr);
void PopTabBarSize(bool pushed);
// ImGui never removes the dockspace's central node, so the main pane would
// stay as a blank area once its last window closed. When it stays empty
// while another pane holds views, that pane becomes the main one and the
// empty one goes. DockBuilder work: before DockSpace() in the frame.
void CollapseEmptyMainPane(const app::AppState& state, UiState& ui, ImGuiID dockspaceId);

// The Settings menu on the menu bar, and the window "All settings..."
// opens.
void DrawSettingsMenu(app::AppState& state, UiState& ui);
void DrawSettingsWindow(app::AppState& state, UiState& ui);
std::string MoveOriginalsLabel(const app::Settings& settings);

void ZoomBy(app::AppState& state, float delta);
void ZoomReset(app::AppState& state);

// Pane bodies, each drawn inside its own Begin/End by DrawFrame.
void DrawShortcutBar(app::AppState& state, UiState& ui);   // inside the host window, under the menu
void DrawNavPane(app::AppState& state, UiState& ui);
// One location's window. Returns true when the user closed it.
bool DrawView(app::AppState& state, UiState& ui, int tabIndex);
// One file's window. Returns true when the user closed it.
bool DrawFileView(app::AppState& state, UiState& ui, int index);
void OpenFindFiles(app::AppState& state, UiState& ui, const std::string& folder, const std::string& query);
void DrawFindFiles(app::AppState& state, UiState& ui);
void DrawDialogs(app::AppState& state, UiState& ui);

} // namespace ui
