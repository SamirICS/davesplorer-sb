// A view: one open location as a dockable window with toolbar, address bar,
// search, file table and status bar.
#include "ui/MainWindow.h"
#include "ui/DragDrop.h"
#include "ui/FileList.h"
#include "ui/Fonts.h"
#include "ui/IconsMaterialDesign.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include "app/Extract.h"
#include "app/FileOps.h"
#include "app/FolderSize.h"
#include "app/Format.h"
#include "app/Image.h"
#include "app/Listing.h"
#include "app/Navigation.h"
#include "app/GitRemote.h"
#include "app/PathUtil.h"
#include "app/Selection.h"
#include "platform/FileSystem.h"
#include "platform/Shell.h"

#include "imgui.h"
#include "imgui_internal.h"
#include "misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ui
{

std::string ViewWindowName(const app::AppState& state, const app::Tab& tab)
{
    return std::string(tab.locked ? ICON_MD_LOCK " " : "") + (tab.pinned ? ICON_MD_PUSH_PIN " " : "") + app::LocationTitle(state, tab.path) + "###view" + std::to_string(tab.id);
}

bool OpenEntryHere(app::AppState& state, UiState& ui, int tabIndex, int entryIndex, std::string& error)
{
    const app::Tab& tab = state.tabs[(size_t)tabIndex];
    if (entryIndex < 0 || entryIndex >= (int)tab.entries.size()) return false;
    const platform::FileEntry& e = tab.entries[(size_t)entryIndex];
    if (app::OpensInApp(state.settings, e))
        {
        OpenFileView(state, ui, e.path);
        return true;
        }
    if (e.isDirectory)
        {
        NavigateView(ui, state.tabs[(size_t)tabIndex], e.path);
        return true;
        }
#if defined(__linux__) || defined(__APPLE__)
    if (!e.isDirectory && app::IsArchiveName(e.name))
        switch (state.settings.archiveDoubleClick)
            {
            case app::ArchiveDoubleClick::Ask:
                // Enter on several archives asks once about all of them.
                if (!(ui.dialogRequested && ui.dialog == Dialog::ExtractChoice)) ui.extractArchives.clear();
                ui.extractArchives.push_back(e.path);
                RequestDialog(ui, Dialog::ExtractChoice);
                return true;
            case app::ArchiveDoubleClick::ExtractHere:
                StartExtract(state.settings, ui, { e.path }, ExtractTarget::Here);
                return true;
            case app::ArchiveDoubleClick::ExtractToFolder:
                StartExtract(state.settings, ui, { e.path }, ExtractTarget::OwnFolder);
                return true;
            case app::ArchiveDoubleClick::Open:
                break;
            }
#endif
    return app::OpenEntry(state, state.tabs[(size_t)tabIndex], entryIndex, error);
}

namespace
{

// Enter or double-click on the selection. Takes the tab by index because
// opening a view reallocates state.tabs.
void OpenSelectedOrFocused(app::AppState& state, UiState& ui, int tabIndex)
{
    std::vector<int> targets;
    std::vector<std::string> extraFolders;
    {
    const app::Tab& tab = state.tabs[(size_t)tabIndex];
    targets = app::SelectedIndices(tab);
    if (targets.empty() && tab.focused >= 0) targets.push_back(tab.focused);
    // Enter on several folders: the first opens here, the others each get
    // a view, the way Explorer would give each its own window.
    bool firstFolder = true;
    std::vector<int> kept;
    for (int i : targets)
        {
        const platform::FileEntry& e = tab.entries[(size_t)i];
        if (e.isDirectory && !firstFolder) extraFolders.push_back(e.path);
        else kept.push_back(i);
        if (e.isDirectory) firstFolder = false;
        }
    targets = kept;
    }
    std::string error;
    for (int i : targets)
        if (!OpenEntryHere(state, ui, tabIndex, i, error)) ShowError(ui, error);
    for (const std::string& folder : extraFolders) OpenView(state, ui, folder);
}

void DrawAddressBar(app::AppState& state, UiState& ui, app::Tab& tab, ViewUi& v, float width)
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float height = ImGui::GetFrameHeight();

    if (v.addressEditing)
        {
        ImGui::SetNextItemWidth(width);
        if (v.addressWantFocus)
            {
            ImGui::SetKeyboardFocusHere();
            v.addressWantFocus = false;
            }
        const bool entered = ImGui::InputText("##address", &v.addressText,
                                              ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool active = ImGui::IsItemActive();
        if (entered)
            {
            v.addressEditing = false;
            NavigateView(ui, tab, v.addressText);
            }
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape) || (!active && !ImGui::IsItemActivated() && ImGui::IsItemDeactivated()))
            {
            v.addressEditing = false;
            }
        else if (!active && !ImGui::IsItemFocused() && !ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
            // Clicked somewhere else: leave edit mode, keep the old path.
            v.addressEditing = false;
            }
        return;
        }

    // Breadcrumbs inside a frame-styled child so it reads as one control.
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, style.FrameRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(style.FramePadding.x * 0.5f, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, style.Colors[ImGuiCol_FrameBg]);
    ImGui::BeginChild("##addressbar", ImVec2(width, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x * 0.6f, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_Button, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, CurrentPalette().textMuted);
    const std::vector<app::Crumb> crumbs = app::Breadcrumbs(tab.path);
    std::vector<std::string> labels;
    for (size_t i = 0; i < crumbs.size(); ++i)
        labels.push_back((i == 1 && app::IsDriveRoot(crumbs[i].path)) ? app::LocationTitle(state, crumbs[i].path)
                                                                       : crumbs[i].label);

    // Deep paths do not fit: like Explorer, the leading crumbs collapse into
    // a "..." button that lists them. The last crumb is always shown, and a
    // click-to-edit area is always kept free at the end.
    const float padX = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float chevronW = ImGui::CalcTextSize(ICON_MD_CHEVRON_RIGHT).x;
    const float editArea = height * 1.5f;
    float total = 0.0f;
    std::vector<float> cost(crumbs.size());
    for (size_t i = 0; i < crumbs.size(); ++i)
        {
        cost[i] = ImGui::CalcTextSize(labels[i].c_str()).x + padX + chevronW;
        total += cost[i];
        }
    size_t first = 0;
    if (total > width - editArea)
        {
        const float avail = width - editArea - (ImGui::CalcTextSize(ICON_MD_MORE_HORIZ).x + padX + chevronW);
        while (first + 1 < crumbs.size() && total > avail)
            total -= cost[first++];
        }

    std::string clicked;
    bool haveClick = false;
    if (first > 0)
        {
        if (ImGui::Button(ICON_MD_MORE_HORIZ "###crumbmore", ImVec2(0, height))) ImGui::OpenPopup("crumbmore");
        ImGui::SameLine();
        if (ImGui::BeginPopup("crumbmore"))
            {
            for (size_t i = 0; i < first; ++i)
                if (ImGui::MenuItem((labels[i] + "###crumbmenu" + std::to_string(i)).c_str()))
                    {
                    clicked = crumbs[i].path;
                    haveClick = true;
                    }
            ImGui::EndPopup();
            }
        }
    for (size_t i = first; i < crumbs.size(); ++i)
        {
        if (i > 0)
            {
            ImGui::TextUnformatted(ICON_MD_CHEVRON_RIGHT);
            ImGui::SameLine();
            }
        const bool last = i + 1 == crumbs.size();
        if (last) ImGui::PushStyleColor(ImGuiCol_Text, CurrentPalette().text);
        const std::string id = labels[i] + "###crumb" + std::to_string(i);
        if (ImGui::Button(id.c_str(), ImVec2(0, height)))
            {
            clicked = crumbs[i].path;
            haveClick = true;
            }
        if (last) ImGui::PopStyleColor();
        if (!crumbs[i].path.empty()) FileDropTarget(state, ui, crumbs[i].path);
        ImGui::SameLine();
        }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);

    // The rest of the bar: clicking it turns the crumbs into a text field.
    const float remaining = std::max(ImGui::GetContentRegionAvail().x, editArea * 0.5f);
    if (ImGui::InvisibleButton("###addressclick", ImVec2(remaining, height)))
        {
        v.addressEditing = true;
        v.addressWantFocus = true;
        v.addressText = tab.path;
        }
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    ImGui::EndChild();
    if (haveClick) NavigateView(ui, tab, clicked);
}

// Returns false when the toolbar opened a view (state.tabs moved).
bool DrawToolbar(app::AppState& state, UiState& ui, int tabIndex)
{
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    ViewUi& v = ui.view(tab.id);
    if (IconButton("Back", ICON_MD_ARROW_BACK, "Back (Alt+Left)", app::CanGoBack(tab))) ViewBack(ui, tab);
    ImGui::SameLine();
    if (IconButton("Forward", ICON_MD_ARROW_FORWARD, "Forward (Alt+Right)", app::CanGoForward(tab))) ViewForward(ui, tab);
    ImGui::SameLine();
    if (IconButton("Up", ICON_MD_ARROW_UPWARD, "Up (Alt+Up)", app::CanGoUp(tab))) ViewUp(ui, tab);
    ImGui::SameLine();
    if (IconButton("Refresh", ICON_MD_REFRESH, "Refresh (F5)"))
        {
        app::Rescan(tab);
        ui.treeChildren.clear();
        }
    ImGui::SameLine();

    // Right-hand cluster: view mode, new view, split right, split down.
    // Measured from the real icon widths so a narrow view does not push
    // them off the edge.
    const ImGuiStyle& style = ImGui::GetStyle();
    auto buttonW = [&](const char* icon) { return ImGui::CalcTextSize(icon).x + style.FramePadding.x * 2.0f; };
    const float cluster = buttonW(ICON_MD_ACCOUNT_TREE) + buttonW(ICON_MD_GRID_VIEW) + buttonW(ICON_MD_ADD) +
                          buttonW(ICON_MD_VERTICAL_SPLIT) + buttonW(ICON_MD_HORIZONTAL_SPLIT) + buttonW(ICON_MD_SEARCH) +
                          style.ItemSpacing.x * 6.0f;
    const float avail = ImGui::GetContentRegionAvail().x - cluster - style.ItemSpacing.x;
    const float searchWidth = std::clamp(avail * 0.25f, 90.0f, 320.0f);
    const float addressWidth = std::max(avail - searchWidth, 60.0f);
    DrawAddressBar(state, ui, tab, v, addressWidth);
    ImGui::SameLine();

    ImGui::SetNextItemWidth(searchWidth);
    if (v.searchWantFocus)
        {
        ImGui::SetKeyboardFocusHere();
        v.searchWantFocus = false;
        }
    const std::string hint = std::string("Filter ") + app::LocationTitle(state, tab.path);
    if (ImGui::InputTextWithHint("##search", hint.c_str(), &tab.filter)) app::ApplyView(tab, state.settings);
    if (ImGui::IsItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape) && !tab.filter.empty())
        {
        tab.filter.clear();
        app::ApplyView(tab, state.settings);
        }
    ImGui::SameLine();

    // Everything below this folder, shown in place. Off in This PC, which
    // lists drives rather than a folder to walk.
    if (IconButton("ExpandTree", tab.expandAll ? ICON_MD_UNFOLD_LESS : ICON_MD_ACCOUNT_TREE,
                   tab.expandAll ? "Collapse subfolders (Ctrl+Shift+E)" : "Expand all subfolders (Ctrl+Shift+E)",
                   !tab.path.empty()))
        app::SetExpandAll(tab, state.settings, !tab.expandAll);
    ImGui::SameLine();

    if (IconButton("FindFiles", ICON_MD_SEARCH, "Find files in subfolders (Ctrl+Shift+F)"))
        {
        state.activeTab = tabIndex;
        RequestDialog(ui, Dialog::FindFiles);
        }
    ImGui::SameLine();
    // The toggle sets the default for new views too, as Explorer's view
    // choice sticks.
    const bool thumbs = tab.viewMode == app::ViewMode::Thumbnails;
    if (IconButton("ViewMode", thumbs ? ICON_MD_VIEW_LIST : ICON_MD_GRID_VIEW, thumbs ? "Details view" : "Thumbnails view"))
        {
        tab.viewMode = thumbs ? app::ViewMode::Details : app::ViewMode::Thumbnails;
        state.settings.viewMode = tab.viewMode;
        }
    ImGui::SameLine();

    const std::string path = tab.path;
    const int id = tab.id;
    if (IconButton("NewTab", ICON_MD_ADD, "Open this folder in a new view (Ctrl+T)"))
        {
        OpenView(state, ui, path);
        return false;
        }
    ImGui::SameLine();
    if (IconButton("SplitRight", ICON_MD_VERTICAL_SPLIT, "Split: new view to the right")) RequestSplitView(ui, id, ImGuiDir_Right);
    ImGui::SameLine();
    if (IconButton("SplitDown", ICON_MD_HORIZONTAL_SPLIT, "Split: new view below")) RequestSplitView(ui, id, ImGuiDir_Down);
    return true;
}

} // namespace

// "Open git remote" for the repository holding a folder: one item when it
// has one remote, a submenu naming each when it has several, greyed out
// when the folder is in no repository.
void GitRemoteMenu(UiState& ui, const std::string& folder)
{
    if (ImGui::IsWindowAppearing())
        {
        ui.gitQueryPath = folder;
        ui.gitRemotes = app::FindGitRemotes(folder);
        }
    static const std::vector<app::GitRemote> none;
    const std::vector<app::GitRemote>& remotes = ui.gitQueryPath == folder ? ui.gitRemotes : none;
    auto open = [&](const app::GitRemote& r) {
        std::string error;
        if (!platform::OpenUrl(r.webUrl, error)) ShowError(ui, error);
    };
    auto explain = [](const app::GitRemote& r) {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) return;
        if (r.webUrl.empty()) ImGui::SetTooltip("%s\nnot a web address", r.url.c_str());
        else ImGui::SetTooltip("%s", r.webUrl.c_str());
    };
    if (remotes.size() == 1)
        {
        if (ImGui::MenuItem("Open git remote", nullptr, false, !remotes[0].webUrl.empty())) open(remotes[0]);
        explain(remotes[0]);
        return;
        }
    if (ImGui::BeginMenu("Open git remote", !remotes.empty()))
        {
        for (size_t i = 0; i < remotes.size(); ++i)
            {
            const app::GitRemote& r = remotes[i];
            const std::string where = r.webUrl.empty() ? r.url : r.webUrl.substr(r.webUrl.find("://") + 3);
            const std::string label = r.name + "  " + where + "###remote" + std::to_string(i);
            if (ImGui::MenuItem(label.c_str(), nullptr, false, !r.webUrl.empty())) open(r);
            explain(r);
            }
        ImGui::EndMenu();
        }
}

void DrawRowContextMenu(app::AppState& state, UiState& ui, int tabIndex)
{
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    const bool inFolder = !tab.path.empty();
    const bool haveSelection = app::SelectedCount(tab) > 0;
    const bool focusedIsFolder = tab.focused >= 0 && tab.entries[(size_t)tab.focused].isDirectory;
    const bool focusedIsProgram = tab.focused >= 0 && tab.entries[(size_t)tab.focused].isExecutable;
    const bool focusedIsLauncher = tab.focused >= 0 && tab.entries[(size_t)tab.focused].extension == "desktop";
    const std::string focusedPath = tab.focused >= 0 ? tab.entries[(size_t)tab.focused].path : std::string();
    // What the dash holds, and whether there is a dash at all, are asked as
    // the menu opens rather than once a frame: both are GSettings reads.
    const bool focusedCouldPin = focusedIsProgram || focusedIsLauncher;
    if (ImGui::IsWindowAppearing())
        {
        ui.pinQueryPath = focusedPath;
        ui.pinQueryCanPin = focusedCouldPin && platform::CanPinApplications();
        ui.pinQueryPinned = ui.pinQueryCanPin && platform::IsPinned(focusedPath);
        app::FileViewKind kind{};
        ui.viewQueryViewable = tab.focused >= 0 && !focusedIsFolder &&
                               app::ViewableFileInApp(focusedPath, tab.entries[(size_t)tab.focused].extension, kind);
        }
    const bool canPin = focusedCouldPin && ui.pinQueryPath == focusedPath && ui.pinQueryCanPin;
    const bool pinned = canPin && ui.pinQueryPinned;
    const bool focusedIsViewable = ui.pinQueryPath == focusedPath && ui.viewQueryViewable;
    if (ImGui::MenuItem("Open"))
        {
        OpenSelectedOrFocused(state, ui, tabIndex);
        return;   // views may have changed; `tab` is not to be trusted past here
        }
    if (ImGui::MenuItem("Open in new view", nullptr, false, focusedIsFolder))
        {
        OpenView(state, ui, focusedPath);
        return;
        }
#if defined(__linux__) || defined(__APPLE__)
    if (ImGui::MenuItem("Show programs under here", nullptr, false, focusedIsFolder)) OpenProgramsView(state, ui, focusedPath);
#endif
    // The two ways to open an image, PDF, Markdown or text file, both always on
    // offer whatever the double-click preference says.
    if (ImGui::MenuItem("View in Davesplorer", nullptr, false, focusedIsViewable)) OpenFileView(state, ui, focusedPath);
#if defined(__linux__) || defined(__APPLE__)
    // Offered when everything selected is an archive, and then for all of
    // them at once.
    std::vector<std::string> archives;
    for (int i : app::SelectedIndices(tab))
        {
        const platform::FileEntry& e = tab.entries[(size_t)i];
        if (e.isDirectory || !app::IsArchiveName(e.name))
            {
            archives.clear();
            break;
            }
        archives.push_back(e.path);
        }
    if (!archives.empty())
        {
        if (ImGui::MenuItem("Extract here")) StartExtract(state.settings, ui, archives, ExtractTarget::Here);
        if (ImGui::MenuItem((ExtractToFolderLabel(archives) + "###extractown").c_str())) StartExtract(state.settings, ui, archives, ExtractTarget::OwnFolder);
        if (ImGui::MenuItem("Extract to...", nullptr, false, !ui.fileDialogOpen)) StartExtract(state.settings, ui, archives, ExtractTarget::Choose);
        }
#endif
    // A program is started, not opened: no handler is asked, and it runs in
    // the folder it lives in.
    if (ImGui::MenuItem("Run", nullptr, false, focusedIsProgram))
        {
        std::string error;
        for (int i : app::SelectedIndices(tab))
            {
            const platform::FileEntry& e = tab.entries[(size_t)i];
            if (e.isExecutable && !platform::RunExecutable(e.path, "", error)) ShowError(ui, error);
            }
        }
    // The dash, unlike Run, acts on the focused item alone: one label cannot
    // honestly say "pin" and "unpin" at once for a mixed selection.
#ifdef __linux__
    if (ImGui::MenuItem(pinned ? "Unpin from dash" : "Pin to dash", nullptr, false, canPin))
        {
        std::string error;
        const bool ok = pinned ? platform::UnpinApplication(focusedPath, error)
                               : platform::PinApplication(focusedPath, error);
        if (ok) ui.pinQueryPinned = !pinned;
        else ShowError(ui, error);
        }
#else
    (void)pinned;
    (void)canPin;
#endif
    if (ImGui::MenuItem("Open with default program", nullptr, false, tab.focused >= 0 && !focusedIsFolder))
        {
        std::string error;
        for (const std::string& p : app::SelectedPaths(tab))
            if (!platform::IsDirectory(p) && !platform::OpenWithShell(p, error)) ShowError(ui, error);
        }
    if (ImGui::MenuItem("Show in system file manager"))
        {
        std::string error;
        const std::vector<int> sel = app::SelectedIndices(tab);
        if (!sel.empty() && !platform::ShowInExplorer(tab.entries[(size_t)sel[0]].path, error)) ShowError(ui, error);
        }
    bool selectionHasFolder = false;
    for (int i : app::SelectedIndices(tab)) selectionHasFolder = selectionHasFolder || tab.entries[(size_t)i].isDirectory;
    if (ImGui::MenuItem("Calculate size", nullptr, false, selectionHasFolder && inFolder)) app::CalculateSelectedSizes(tab);
    // A folder row asks about its own repository; anything else, the one
    // the view is in.
    GitRemoteMenu(ui, focusedIsFolder ? focusedPath : tab.path);
    ImGui::Separator();
    std::string clipError;
    if (ImGui::MenuItem("Cut", "Ctrl+X", false, haveSelection && inFolder) && !app::CopySelection(state, tab, true, clipError)) ShowError(ui, clipError);
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, haveSelection && inFolder) && !app::CopySelection(state, tab, false, clipError)) ShowError(ui, clipError);
    if (ImGui::MenuItem("Copy as path"))
        {
        std::string text;
        for (const std::string& p : app::SelectedPaths(tab)) text += (text.empty() ? "" : "\n") + p;
        ImGui::SetClipboardText(text.c_str());
        }
    ImGui::Separator();
    if (ImGui::MenuItem("Rename", "F2", false, haveSelection && inFolder))
        {
        const std::vector<int> sel = app::SelectedIndices(tab);
        ui.dialogEntry = sel[0];
        ui.dialogText = tab.entries[(size_t)sel[0]].name;
        RequestDialog(ui, Dialog::Rename);
        }
    if (ImGui::MenuItem("Delete", "Del", false, haveSelection && inFolder))
        {
        ui.deletePermanent = false;
        ui.dialogMessage = "Are you sure you want to move the selected items to the Recycle Bin?";
        RequestDialog(ui, Dialog::Delete);
        }
}

void DrawBackgroundContextMenu(app::AppState& state, UiState& ui, app::Tab& tab)
{
    const bool inFolder = !tab.path.empty();
    if (ImGui::MenuItem("New folder", "Ctrl+Shift+N", false, inFolder))
        {
        ui.dialogText = app::UniqueNewName(tab, "New folder");
        RequestDialog(ui, Dialog::NewFolder);
        }
    if (ImGui::MenuItem("New text file", nullptr, false, inFolder))
        {
        ui.dialogText = app::UniqueNewName(tab, "New Text Document.txt");
        RequestDialog(ui, Dialog::NewFile);
        }
    ImGui::Separator();
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, app::CanPaste(state, tab))) StartPaste(state, ui, tab);
    DrawUndoMenuItems(state, ui);
    ImGui::Separator();
    if (ImGui::MenuItem("Select all", "Ctrl+A")) app::SelectAll(tab);
    ImGui::Separator();
    if (ImGui::MenuItem("Refresh", "F5")) app::Rescan(tab);
#if defined(__linux__) || defined(__APPLE__)
    if (ImGui::MenuItem("Show programs in this folder", "Ctrl+Shift+P", false, inFolder)) OpenProgramsView(state, ui, tab.path);
#endif
    if (ImGui::MenuItem("Open terminal here", nullptr, false, inFolder))
        {
        std::string error;
        if (!platform::OpenTerminalAt(tab.path, error)) ShowError(ui, error);
        }
    GitRemoteMenu(ui, tab.path);
}

void NoticeNewListing(app::Tab& tab, ViewUi& v)
{
    if (v.seenGeneration == tab.listingGeneration) return;
    v.seenGeneration = tab.listingGeneration;
    // A new listing normally starts at the top, but if it arrived with a
    // focused item -- a command-line /select, or a file kept across a
    // refresh -- bring that into view instead, the way Explorer does.
    // Not when the folder was only re-read because another program changed
    // it: the list stays where the user was reading it.
    if (tab.quietGeneration == tab.listingGeneration) {}
    else if (tab.focused >= 0) v.scrollToEntry = tab.focused;
    else ImGui::SetScrollY(0.0f);
    // A reload replaces the items the lasso was drawn over; cancel it.
    v.lassoPending = v.lassoActive = false;
}

void BeginLassoPress(app::Tab& tab, ViewUi& v)
{
    const ImGuiIO& io = ImGui::GetIO();
    v.lassoPending = true;
    v.lassoActive = false;
    v.lassoAnchor = io.MousePos;
    // The press may be outside the scrolling window (the right margin), so
    // the scroll it was made at is read on the list's next draw.
    v.lassoScrollKnown = false;
    v.lassoScrollCarry = 0.0f;
    v.lassoAdditive = io.KeyCtrl || io.KeyShift;
    v.lassoBase = tab.selected;
}

ImRect UpdateLasso(UiState& ui, app::Tab& tab, ViewUi& v, float topInset)
{
    ImRect rect;
    if (!v.lassoPending && !v.lassoActive) return rect;
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const ImGuiIO& io = ImGui::GetIO();

    // The anchor is pinned to the content it was pressed on, so when the
    // list scrolls it moves with the items and the band stretches back to
    // where it began, possibly far off screen.
    if (!v.lassoScrollKnown)
        {
        v.lassoScroll = window->Scroll;
        v.lassoScrollKnown = true;
        }
    const ImVec2 anchor(v.lassoAnchor.x - (window->Scroll.x - v.lassoScroll.x),
                        v.lassoAnchor.y - (window->Scroll.y - v.lassoScroll.y));

    // Grow the rectangle from its anchor to the mouse, and promote a
    // pending press to an active lasso once the mouse has moved. A plain
    // lasso replaces the selection; Ctrl/Shift adds to it.
    const ImVec2 m = io.MousePos;
    rect = ImRect(ImVec2(std::min(anchor.x, m.x), std::min(anchor.y, m.y)),
                  ImVec2(std::max(anchor.x, m.x), std::max(anchor.y, m.y)));
    if (v.lassoPending && (std::fabs(m.x - anchor.x) + std::fabs(m.y - anchor.y)) > 4.0f)
        {
        v.lassoPending = false;
        v.lassoActive = true;
        if (!v.lassoAdditive) app::ClearSelection(tab);
        }
    if (!v.lassoActive) return rect;

    // Held above or below the list, scroll toward the mouse, faster the
    // further out it is -- the speeds ImGui's own box-select uses. The
    // mouse need not move, so the host is asked to keep drawing.
    const float top = window->InnerRect.Min.y + topInset;
    const float bottom = window->InnerRect.Max.y;
    const float dist = m.y < top ? m.y - top : (m.y > bottom ? m.y - bottom : 0.0f);
    const bool canScroll = (dist < 0.0f && window->Scroll.y > 0.0f) || (dist > 0.0f && window->Scroll.y < window->ScrollMax.y);
    if (!canScroll)
        {
        v.lassoScrollCarry = 0.0f;
        return rect;
        }
    const float fontSize = ImGui::GetFontSize();
    const float speed = fontSize * 35.0f * ImLinearRemapClamp(fontSize, fontSize * 5.0f, 1.0f, 4.0f, std::fabs(dist));
    v.lassoScrollCarry += (dist < 0.0f ? -speed : speed) * io.DeltaTime;
    const float step = std::trunc(v.lassoScrollCarry);
    if (step != 0.0f)
        {
        ImGui::SetScrollY(window->Scroll.y + step);
        v.lassoScrollCarry -= step;
        }
    ui.animating = true;
    return rect;
}

void ApplyLasso(app::Tab& tab, ViewUi& v, const ImRect& lasso, const LassoLayout& layout)
{
    if (!v.lassoActive) return;
    // Every item by its computed place, not just the ones drawn: the list
    // clipper skips what is scrolled away, and a band dragged past the edge
    // covers exactly those. The highlight follows on the next frame.
    const int columns = std::max(1, layout.columns);
    for (size_t pos = 0; pos < tab.visible.size(); ++pos)
        {
        const int entryIndex = tab.visible[pos];
        const ImVec2 min(layout.origin.x + (float)((int)pos % columns) * layout.pitch.x,
                         layout.origin.y + (float)((int)pos / columns) * layout.pitch.y);
        const ImVec2 max(min.x + layout.size.x, min.y + layout.size.y);
        const bool inLasso = lasso.Min.y < max.y && lasso.Max.y > min.y &&
                             (layout.verticalOnly || (lasso.Min.x < max.x && lasso.Max.x > min.x));
        const bool base = entryIndex < (int)v.lassoBase.size() && v.lassoBase[(size_t)entryIndex];
        tab.selected[(size_t)entryIndex] = (v.lassoAdditive ? (base || inLasso) : inLasso) ? 1 : 0;
        }
}

void DrawLassoBand(const ViewUi& v, const ImRect& lasso)
{
    if (!v.lassoActive) return;
    // Clamped to the scrolling body so it does not paint over a frozen
    // header.
    ImRect band = lasso;
    band.ClipWith(ImGui::GetCurrentWindow()->ClipRect);
    if (band.Min.x >= band.Max.x || band.Min.y >= band.Max.y) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(band.Min, band.Max, WithAlpha(CurrentPalette().accent, 40));
    dl->AddRect(band.Min, band.Max, WithAlpha(CurrentPalette().accent, 180));
}

void EndLassoOnRelease(app::Tab& tab, ViewUi& v)
{
    if (!ImGui::IsMouseReleased(ImGuiMouseButton_Left) || !(v.lassoActive || v.lassoPending)) return;
    // A pending lasso that never moved was a plain background click, so
    // it clears the selection; an active one keeps what it gathered.
    if (v.lassoPending && !v.lassoActive) app::ClearSelection(tab);
    v.lassoPending = v.lassoActive = false;
}

void ResolveListClicks(app::AppState& state, UiState& ui, int tabIndex, const ListClicks& clicks)
{
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    ViewUi& v = ui.view(tab.id);
    ImGuiIO& io = ImGui::GetIO();
    if (clicks.pendingToggle >= 0)
        {
        // The arrow only opens and closes; it never moves the selection,
        // which is why it is resolved before anything else.
        const int entryIndex = clicks.pendingToggle;
        if (entryIndex < (int)tab.nodes.size() && tab.nodes[(size_t)entryIndex].expanded)
            app::CollapseEntry(tab, state.settings, entryIndex);
        else
            app::ExpandEntry(tab, state.settings, entryIndex);
        }
    else if (clicks.pendingContext >= 0)
        {
        const int entryIndex = tab.visible[(size_t)clicks.pendingContext];
        if (!(entryIndex < (int)tab.selected.size() && tab.selected[(size_t)entryIndex]))
            app::ClickSelect(tab, clicks.pendingContext, false, false);
        tab.focused = entryIndex;
        ImGui::OpenPopup("RowContext");
        }
    else if (clicks.pendingClick >= 0)
        {
        if (clicks.pendingDouble)
            {
            app::ClickSelect(tab, clicks.pendingClick, false, false);
            std::string error;
            if (!OpenEntryHere(state, ui, tabIndex, tab.visible[(size_t)clicks.pendingClick], error)) ShowError(ui, error);
            }
        else
            {
            app::ClickSelect(tab, clicks.pendingClick, io.KeyCtrl, io.KeyShift);
            }
        }
    else if (ImGui::IsWindowHovered() && !clicks.itemHovered && !ImGui::IsAnyItemHovered() && !ImGui::IsDragDropActive())
        {
        // Press in empty space begins a rubber-band; it stays pending (and
        // the selection untouched) until the mouse moves, so a plain click
        // still just clears the selection on release.
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) BeginLassoPress(tab, v);
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) ImGui::OpenPopup("BackgroundContext");
        }
}

void DrawListPopups(app::AppState& state, UiState& ui, int tabIndex)
{
    if (ImGui::BeginPopup("RowContext"))
        {
        DrawRowContextMenu(state, ui, tabIndex);
        ImGui::EndPopup();
        }
    if (ImGui::BeginPopup("BackgroundContext"))
        {
        DrawBackgroundContextMenu(state, ui, state.tabs[(size_t)tabIndex]);
        ImGui::EndPopup();
        }
}

std::string ShownName(const app::Tab& tab, const platform::FileEntry& e, const app::Settings& settings)
{
    if (!settings.showExtensions && !e.isDirectory && !e.extension.empty() && !tab.path.empty())
        return e.name.substr(0, e.name.size() - e.extension.size() - 1);
    return e.name;
}

std::string RowId(const app::Tab& tab, int entryIndex)
{
    if (entryIndex < 0 || entryIndex >= (int)tab.entries.size()) return std::string();
    const platform::FileEntry& e = tab.entries[(size_t)entryIndex];
    if (entryIndex >= (int)tab.nodes.size() || tab.nodes[(size_t)entryIndex].parent < 0) return e.name;
    std::string id = e.path.size() > tab.path.size() + 1 ? e.path.substr(tab.path.size() + 1) : e.name;
    for (char& c : id)
        if (c == '/' || c == '\\') c = '|';
    return id;
}

namespace
{

// Keys that act on the list. Only while this view (or a child of it) has
// focus, nobody is typing, and no popup is up.
void HandleListKeys(app::AppState& state, UiState& ui, int tabIndex)
{
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    ViewUi& v = ui.view(tab.id);
    const bool shift = io.KeyShift, ctrl = io.KeyCtrl;
    const int before = tab.focused;

    // In the grid a row is `cols` items, so Up/Down step by that and
    // Left/Right by one; the table has one item per row.
    const bool grid = tab.viewMode == app::ViewMode::Thumbnails;
    const int cols = grid ? std::max(1, v.gridColumns) : 1;
    const int page = grid ? cols * std::max(1, v.gridRowsVisible) : 15;
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))  app::MoveFocus(tab, cols, false, shift, ctrl);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))    app::MoveFocus(tab, -cols, false, shift, ctrl);
    if (grid && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) app::MoveFocus(tab, 1, false, shift, ctrl);
    if (grid && ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  app::MoveFocus(tab, -1, false, shift, ctrl);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown))   app::MoveFocus(tab, page, false, shift, ctrl);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp))     app::MoveFocus(tab, -page, false, shift, ctrl);
    if (ImGui::IsKeyPressed(ImGuiKey_Home))       app::MoveFocus(tab, -1, true, shift, ctrl);
    if (ImGui::IsKeyPressed(ImGuiKey_End))        app::MoveFocus(tab, 1, true, shift, ctrl);
    if (tab.focused != before) v.scrollToEntry = tab.focused;

    if (ImGui::IsKeyPressed(ImGuiKey_Space) && ctrl && tab.focused >= 0)
        tab.selected[(size_t)tab.focused] = tab.selected[(size_t)tab.focused] ? 0 : 1;
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter))
        {
        OpenSelectedOrFocused(state, ui, tabIndex);
        return;   // may have opened views and moved state.tabs
        }
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace)) ViewBack(ui, tab);
    if (ImGui::IsKeyPressed(ImGuiKey_F2) && app::SelectedCount(tab) == 1 && !tab.path.empty())
        {
        ui.dialogEntry = app::SelectedIndices(tab)[0];
        ui.dialogText = tab.entries[(size_t)ui.dialogEntry].name;
        RequestDialog(ui, Dialog::Rename);
        }
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) && app::SelectedCount(tab) > 0 && !tab.path.empty())
        {
        const int n = app::SelectedCount(tab);
        ui.deletePermanent = shift;
        ui.dialogMessage = shift
            ? "Are you sure you want to permanently delete " + (n == 1 ? "this item" : "these " + std::to_string(n) + " items") + "?"
            : "Are you sure you want to move " + (n == 1 ? "this item" : "these " + std::to_string(n) + " items") + " to the Recycle Bin?";
        RequestDialog(ui, Dialog::Delete);
        }
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) app::SelectAll(tab);
    std::string clipError;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false) && !tab.path.empty() && !app::CopySelection(state, tab, false, clipError)) ShowError(ui, clipError);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_X, false) && !tab.path.empty() && !app::CopySelection(state, tab, true, clipError)) ShowError(ui, clipError);
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false) && app::CanPaste(state, tab)) StartPaste(state, ui, tab);
}

// A folder's Size cell: blank until measured, then its total. A total
// still climbing is faint, as is a folder on a network drive the toggle
// passed over.
void DrawFolderSizeCell(const app::Tab& tab, int entryIndex)
{
    using app::foldersize::State;
    const uint8_t raw = (size_t)entryIndex < tab.sizeState.size() ? tab.sizeState[(size_t)entryIndex] : 0;
    const State st = (State)(raw & ~app::foldersize::kPartialBit);
    const bool partial = (raw & app::foldersize::kPartialBit) != 0;
    const uint64_t bytes = tab.entries[(size_t)entryIndex].size;
    std::string text;
    const char* tip = nullptr;
    switch (st)
        {
        case State::Done:
            text = app::SizeInKB(bytes) + (partial ? "+" : "");
            if (partial) tip = "At least this much: part of it could not be read, or is on a network drive.";
            break;
        case State::Running: text = app::SizeInKB(bytes) + " \u2026"; break;
        case State::Queued:  text = "\u2026"; break;
        case State::Skipped:
            text = "\u2014";
            tip = "On a network drive, so Folder sizes leaves it alone. Right-click > Calculate size to measure it.";
            break;
        case State::None:    return;
        }
    const float w = ImGui::CalcTextSize(text.c_str()).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
    if (st == State::Done) MutedText(text.c_str());
    else FaintText(text.c_str());
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
}

void DrawFileTable(app::AppState& state, UiState& ui, int tabIndex)
{
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    ViewUi& v = ui.view(tab.id);
    const app::Settings& settings = state.settings;
    const float scale = ImGui::GetStyle().FontScaleMain * ImGui::GetStyle().FontScaleDpi;

    // Fixed column widths with horizontal scrolling, as Explorer does: a
    // narrow view scrolls sideways instead of crushing the Name column.
    const ImGuiTableFlags flags = ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_Hideable |
                                  ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_ScrollX | ImGuiTableFlags_NoBordersInBody | ImGuiTableFlags_SizingFixedFit;
    // Leave a small empty strip on the right of the list. It is always
    // present, whatever the column widths, so a rubber-band always has an
    // empty place to start from -- even in a folder that fills the height.
    const float lassoMargin = 24.0f * scale;
    const ImVec2 tableOuter(std::max(ImGui::GetContentRegionAvail().x - lassoMargin, 160.0f), 0.0f);
    if (!ImGui::BeginTable("FileTable", 4, flags, tableOuter)) return;

    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHide |
                                    ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortAscending, 300.0f * scale, 0);
    ImGui::TableSetupColumn("Date modified", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 150.0f * scale, 1);
    ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 130.0f * scale, 2);
    ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_PreferSortDescending, 90.0f * scale, 3);
    ImGui::TableHeadersRow();

    // The table's sort state is the source of truth; the tab follows it.
    if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs())
        {
        if (specs->SpecsCount > 0)
            {
            const app::SortColumn column = (app::SortColumn)specs->Specs[0].ColumnUserID;
            const bool ascending = specs->Specs[0].SortDirection != ImGuiSortDirection_Descending;
            if (column != tab.sort.column || ascending != tab.sort.ascending)
                {
                tab.sort.column = column;
                tab.sort.ascending = ascending;
                app::ApplyView(tab, settings);
                }
            }
        specs->SpecsDirty = false;
        }

    NoticeNewListing(tab, v);
    const ImRect lassoRect = UpdateLasso(ui, tab, v, ImGui::TableGetHeaderRowHeight());

    const ImVec4 selectedBg = ImGui::ColorConvertU32ToFloat4(WithAlpha(CurrentPalette().accent, 70));
    const ImVec4 hoveredBg  = ImGui::ColorConvertU32ToFloat4(WithAlpha(CurrentPalette().accent, 40));
    ImGui::PushStyleColor(ImGuiCol_Header, selectedBg);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, hoveredBg);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, selectedBg);

    ListClicks clicks;
    LassoLayout lassoLayout;
    lassoLayout.verticalOnly = true;

    ImGuiListClipper clipper;
    clipper.Begin((int)tab.visible.size());
    if (v.scrollToEntry >= 0)
        {
        const int pos = app::VisiblePosOf(tab, v.scrollToEntry);
        if (pos >= 0) clipper.IncludeItemByIndex(pos);
        }
    while (clipper.Step())
        {
        // Rows are one height, measured by the clipper on its first step;
        // row n is where the clipper itself would seek to for it.
        lassoLayout.origin.y = (float)(clipper.StartPosY + clipper.StartSeekOffsetY);
        lassoLayout.pitch.y = lassoLayout.size.y = clipper.ItemsHeight;
        for (int pos = clipper.DisplayStart; pos < clipper.DisplayEnd; ++pos)
            {
            const int entryIndex = tab.visible[(size_t)pos];
            const platform::FileEntry& e = tab.entries[(size_t)entryIndex];
            const bool isSelected = entryIndex < (int)tab.selected.size() && tab.selected[(size_t)entryIndex];

            ImGui::TableNextRow();
            ImGui::TableNextColumn();

            const std::string shownName = ShownName(tab, e, settings);

            if (v.scrollToEntry == entryIndex)
                {
                ImGui::SetScrollHereY(0.5f);
                v.scrollToEntry = -1;
                }

            // The selectable carries only the ID ("###name" shows nothing),
            // so the icon can be drawn in its own tint and the name in text
            // color on top of it. The ID is the file name, which is what the
            // tests refer to.
            const std::string label = "###" + RowId(tab, entryIndex);
            const ImVec2 rowStart = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::Selectable(label.c_str(), isSelected,
                ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_AllowOverlap);
            const bool rowHoveredNow = ImGui::IsItemHovered();
            if (!tab.path.empty()) FileDragSource(state, ui, tab, entryIndex);
            if (e.isDirectory && FileDropTarget(state, ui, e.path)) ui.rowDropHovered = true;

            // A row from an expanded subfolder steps in, so the shape of
            // the tree is visible at a glance. Every folder in a tree gets
            // an arrow, top-level ones included, so one can be opened on
            // its own without expanding everything.
            const app::TreeNode node = entryIndex < (int)tab.nodes.size() ? tab.nodes[(size_t)entryIndex] : app::TreeNode{};
            const bool inTree = tab.expandAll || node.parent >= 0 || node.loaded || node.pending;
            const float twistyW = ImGui::CalcTextSize(ICON_MD_CHEVRON_RIGHT).x + ImGui::GetStyle().ItemInnerSpacing.x;
            const float indent = (float)node.depth * ImGui::GetFontSize() + (inTree ? twistyW : 0.0f);

            // Cut items are ghosted until they are pasted, as in Explorer.
            const bool isCut = state.clipboard.cut && std::find(state.clipboard.paths.begin(), state.clipboard.paths.end(), e.path) != state.clipboard.paths.end();
            const char* icon = IconForEntry(e);
            const float iconW = ImGui::CalcTextSize(icon).x;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (inTree && e.isDirectory && !e.isReparsePoint)
                dl->AddText(ImVec2(rowStart.x + indent - twistyW, rowStart.y), CurrentPalette().textFaint,
                            node.expanded ? ICON_MD_EXPAND_MORE : ICON_MD_CHEVRON_RIGHT);
            dl->AddText(ImVec2(rowStart.x + indent, rowStart.y), isCut ? WithAlpha(IconTintForEntry(e), 110) : IconTintForEntry(e), icon);
            dl->AddText(ImVec2(rowStart.x + indent + iconW + ImGui::GetStyle().ItemInnerSpacing.x, rowStart.y),
                        (e.isHidden || isCut) ? CurrentPalette().textFaint : CurrentPalette().text, shownName.c_str());

            if (rowHoveredNow) clicks.itemHovered = true;
            if (clicked)
                {
                clicks.pendingClick = pos;
                clicks.pendingDouble = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                }
            // The arrow is painted over the row rather than being part of
            // it, so it gets its own button on top: the selectable allows
            // overlap, which hands a click here to this instead of to the
            // row, and opening a folder never moves the selection.
            if (inTree && e.isDirectory && !e.isReparsePoint)
                {
                ImGui::SetCursorScreenPos(ImVec2(rowStart.x + indent - twistyW, rowStart.y));
                const std::string twistyId = "###twisty_" + RowId(tab, entryIndex);
                if (ImGui::InvisibleButton(twistyId.c_str(), ImVec2(twistyW, ImGui::GetTextLineHeight())))
                    clicks.pendingToggle = entryIndex;
                if (ImGui::IsItemHovered()) clicks.itemHovered = true;
                }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) clicks.pendingContext = pos;
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_DelayNormal) && e.isReparsePoint)
                ImGui::SetTooltip("Link: %s", e.path.c_str());

            ImGui::TableNextColumn();
            if (e.modified != 0) MutedText(platform::FormatDateTime(e.modified).c_str());

            ImGui::TableNextColumn();
            MutedText(tab.typeNames.size() > (size_t)entryIndex ? tab.typeNames[(size_t)entryIndex].c_str() : "");

            ImGui::TableNextColumn();
            if (!e.isDirectory || tab.path.empty())
                {
                const std::string size = tab.path.empty() ? app::HumanSize(e.size) : app::SizeInKB(e.size);
                const float w = ImGui::CalcTextSize(size.c_str()).x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
                MutedText(size.c_str());
                }
            else
                DrawFolderSizeCell(tab, entryIndex);
            }
        }
    ImGui::PopStyleColor(3);

    // Rows read as full-width, so the band selects by vertical overlap: a
    // drag anywhere down the list (the right margin included) grabs the
    // rows its height covers.
    if (lassoLayout.pitch.y > 0.0f) ApplyLasso(tab, v, lassoRect, lassoLayout);
    DrawLassoBand(v, lassoRect);
    EndLassoOnRelease(tab, v);
    ResolveListClicks(state, ui, tabIndex, clicks);
    DrawListPopups(state, ui, tabIndex);
    ImGui::EndTable();
}

void DrawStatusBar(app::AppState& state, UiState& ui, app::Tab& tab)
{
    const int selected = app::SelectedCount(tab);
    std::string text = std::to_string(tab.visible.size()) + (tab.visible.size() == 1 ? " item" : " items");
    if (!tab.filter.empty()) text += " (of " + std::to_string(tab.entries.size()) + ")";
    if (selected > 0)
        {
        text += "    " + std::to_string(selected) + (selected == 1 ? " item selected" : " items selected");
        const uint64_t bytes = app::SelectedBytes(tab);
        if (bytes > 0) text += "  " + app::HumanSize(bytes);
        }
    if (!state.clipboard.paths.empty())
        text += "    " + std::to_string(state.clipboard.paths.size()) + (state.clipboard.cut ? " cut" : " copied");
    // An expansion fills in over several frames, so say so rather than let
    // the count climb with no explanation.
    if (tab.scanning) text += "    scanning subfolders...";
    if (tab.scanTruncated) text += "    stopped at " + std::to_string(app::kMaxTreeEntries) + " items";
    if (tab.sizing) text += "    measuring folders...";
    ImGui::Separator();
    ImGui::AlignTextToFramePadding();
    MutedText(text.c_str());
    if (!state.statusMessage.empty())
        {
        ImGui::SameLine();
        FaintText(state.statusMessage.c_str());
        }

    // Right end: new folder, a terminal here, and the real Explorer on the
    // same folder. The first two need a real folder, so they are greyed
    // out on This PC.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float buttonsW = ImGui::CalcTextSize(ICON_MD_CREATE_NEW_FOLDER).x + ImGui::CalcTextSize(ICON_MD_TERMINAL).x +
                           ImGui::CalcTextSize(ICON_MD_OPEN_IN_NEW).x + style.FramePadding.x * 6.0f + style.ItemSpacing.x * 2.0f;
    ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - buttonsW));
    const bool inFolder = !tab.path.empty();
    if (IconButton("NewFolder", ICON_MD_CREATE_NEW_FOLDER, "New folder (Ctrl+Shift+N)", inFolder))
        {
        ui.dialogText = app::UniqueNewName(tab, "New folder");
        RequestDialog(ui, Dialog::NewFolder);
        }
    ImGui::SameLine();
    if (IconButton("Terminal", ICON_MD_TERMINAL, "Open terminal here", inFolder))
        {
        std::string error;
        if (!platform::OpenTerminalAt(tab.path, error)) ShowError(ui, error);
        }
    ImGui::SameLine();
    if (IconButton("Explorer", ICON_MD_OPEN_IN_NEW, "Open this folder in Windows Explorer"))
        {
        std::string error;
        if (!platform::OpenFolderInExplorer(tab.path, error)) ShowError(ui, error);
        }
}

void DrawViewContents(app::AppState& state, UiState& ui, int tabIndex)
{
    if (!DrawToolbar(state, ui, tabIndex)) return;

    app::Tab& tab = state.tabs[(size_t)tabIndex];
    // Only a view being drawn asks for sizes, and only one with a Size
    // column to put them in.
    app::UpdateFolderSizes(tab, state.settings, tab.viewMode != app::ViewMode::Thumbnails);
    // The status bar holds buttons now, so it is a frame tall, not a line.
    const float statusHeight = state.settings.showStatusBar
                                   ? ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2
                                   : 0.0f;
    const ImVec2 listSize(0, ImGui::GetContentRegionAvail().y - statusHeight);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, CurrentPalette().surface);
    ImGui::BeginChild("##listarea", listSize, ImGuiChildFlags_None);
    ImGui::PopStyleColor();
    if (!tab.error.empty())
        {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, CurrentPalette().danger);
        ImGui::TextWrapped("%s", tab.error.c_str());
        ImGui::PopStyleColor();
        }
    else if (tab.entries.empty() && !tab.path.empty())
        {
        ImGui::Spacing();
        MutedText("This folder is empty.");
        ImGuiWindow* area = ImGui::GetCurrentWindow();
        FileDropTargetRect(state, ui, tab.path, area->InnerRect, area->GetID("##emptydrop"));
        }
    else
        {
        if (tab.viewMode == app::ViewMode::Thumbnails) DrawThumbnailGrid(state, ui, tabIndex);
        else DrawFileTable(state, ui, tabIndex);
        // The list background (and any non-folder row) drops into the folder
        // being shown. Done here at the child level, not inside the table:
        // inside BeginTable the clip rect is a narrow per-column region, so
        // the drop's hover test would miss most of the list.
        if (!tab.path.empty() && !ui.rowDropHovered)
            {
            ImGuiWindow* area = ImGui::GetCurrentWindow();
            FileDropTargetRect(state, ui, tab.path, area->InnerRect, area->GetID("##listdrop"));
            }
        // A press in the empty right-hand margin (outside the table) also
        // begins a rubber-band; the table's own handling promotes and draws
        // it. This is the always-available start point for a packed folder.
        ViewUi& v = ui.view(tab.id);
        if (!tab.path.empty() && !v.lassoActive && !v.lassoPending && !ImGui::IsDragDropActive() &&
            ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            BeginLassoPress(tab, v);
        }
    ImGui::EndChild();
    HandleListKeys(state, ui, tabIndex);

    if (state.settings.showStatusBar) DrawStatusBar(state, ui, state.tabs[(size_t)tabIndex]);
}

} // namespace

bool DrawView(app::AppState& state, UiState& ui, int tabIndex)
{
    app::Tab& tab = state.tabs[(size_t)tabIndex];
    ViewUi& v = ui.view(tab.id);

    const bool wantFront = v.wantFocus;
    if (v.wantFocus)
        {
        ImGui::SetNextWindowFocus();
        v.wantFocus = false;
        }
    if (v.dockHint != 0)
        {
        ImGui::SetNextWindowDockID(v.dockHint, ImGuiCond_Always);
        v.dockHint = 0;
        }
    else if (!v.shown)
        {
        // A brand-new view joins the main area; one restored from the
        // layout file keeps whatever place it had.
        ImGui::SetNextWindowDockID(ui.defaultViewDock, ImGuiCond_FirstUseEver);
        }
    v.shown = true;

    const std::string name = ViewWindowName(state, tab);
    bool open = true;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6, 6));
    const bool visible = PaneBegin(state, name.c_str(), &open, ImGuiWindowFlags_NoCollapse);
    ImGui::PopStyleVar();
    // Right-click on the view's tab (its title bar when floating): straight
    // after Begin the last item is that tab, even for a tab not in front.
    if (ImGui::BeginPopupContextItem("###viewtab"))
        {
        if (ImGui::MenuItem(tab.pinned ? "Remove pin" : "Pin")) app::SetPinned(state, tabIndex, !tab.pinned);
        if (ImGui::MenuItem(tab.locked ? "Unlock tab" : "Lock tab")) tab.locked = !tab.locked;
        ImGui::EndPopup();
        }
    if (visible)
        {
        v.dockId = ImGui::GetWindowDockID();
        // The focused view is the one menus, shortcuts and the navigation
        // pane act on.
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows))
            {
            state.activeTab = tabIndex;
            ui.activeFileView = -1;
            }
        }
    const bool body = PaneAfterBegin(state, ui, visible, wantFront);
    if (visible) DrawViewContents(state, ui, tabIndex);
    PaneEnd(body);
    return !open;
}

} // namespace ui
