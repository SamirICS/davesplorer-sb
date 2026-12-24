#include "app/AppState.h"
#include "app/FolderSize.h"
#include "app/Layout.h"
#include "app/Image.h"
#include "app/Listing.h"
#include "app/Navigation.h"
#include "app/PathUtil.h"
#include "app/TextFile.h"
#include "app/TreeScan.h"
#include "platform/Clipboard.h"
#include "platform/FolderWatch.h"
#include "platform/Strings.h"

#include <algorithm>
#include <cstring>

namespace app
{

Tab& AppState::active()
{
    if (tabs.empty()) tabs.emplace_back();
    activeTab = std::clamp(activeTab, 0, (int)tabs.size() - 1);
    return tabs[(size_t)activeTab];
}

const Tab& AppState::active() const
{
    const int i = std::clamp(activeTab, 0, (int)tabs.size() - 1);
    return tabs[(size_t)i];
}

void InitAppState(AppState& state, const std::string& exeDir, const std::string& configDir)
{
    state.exeDir = exeDir;
    state.settingsFile = JoinPath(configDir.empty() ? exeDir : configDir, "settings.ini");
    state.layoutFile   = JoinPath(configDir.empty() ? exeDir : configDir, "imgui.ini");
    state.layoutsDir   = JoinPath(configDir.empty() ? exeDir : configDir, "layouts");
    state.sessionFile  = JoinPath(configDir.empty() ? exeDir : configDir, std::string("session.") + kLayoutExtension);
    LoadSettings(state.settingsFile, state.settings);
    state.savedSettingsText = SerializeSettings(state.settings);

    state.quickAccess = platform::GetKnownFolders();
    state.drives      = platform::GetDrives();

    std::string start = state.settings.startPath;
    if (!start.empty() && !platform::IsDirectory(start)) start.clear();
    if (start.empty())
        {
        // First run, or the remembered folder is gone: the user's home is a
        // more useful place than This PC.
        for (const platform::KnownFolder& kf : state.quickAccess)
            if (kf.kind == platform::KnownFolderKind::Home) start = kf.path;
        }
    state.tabs.clear();
    state.unavailablePins.clear();
    // Each pinned view keeps the id it had, which is what imgui.ini knows
    // its window by, so it reopens docked where it was.
    int maxId = 0;
    for (const PinnedView& pin : state.settings.pinnedViews)
        {
        const bool taken = std::any_of(state.tabs.begin(), state.tabs.end(), [&](const Tab& t) { return t.id == pin.id; }) ||
                           std::any_of(state.unavailablePins.begin(), state.unavailablePins.end(), [&](const PinnedView& p) { return p.id == pin.id; });
        if (taken) continue;
        // Its id stays reserved either way, so no new view takes it.
        maxId = std::max(maxId, pin.id);
        if (!pin.path.empty() && !platform::IsDirectory(pin.path))
            {
            state.unavailablePins.push_back(pin);
            continue;
            }
        state.nextTabId = pin.id;
        Tab& tab = state.tabs[(size_t)OpenTab(state, pin.path)];
        tab.pinned = true;
        tab.viewMode = pin.viewMode;
        }
    state.nextTabId = maxId + 1;
    // The Programs window open at the last exit, if its folder is still there.
    while (!state.programViews.empty()) CloseProgramsView(state, 0);
    if (!state.settings.programsRoot.empty() && platform::IsDirectory(state.settings.programsRoot))
        OpenProgramsView(state, state.settings.programsRoot);
    for (int i = 0; i < (int)state.tabs.size(); ++i)
        if (state.tabs[(size_t)i].path == NormalizePath(start))
            {
            state.activeTab = i;
            return;
            }
    OpenTab(state, start);
}

bool ApplyStartArgument(AppState& state, const std::string& argument)
{
    std::string raw = argument;
    // Explorer's own switches, so a program that runs
    // `explorer.exe /select,"file"` or `/e,folder` can run davesplorer.exe
    // with the same arguments unchanged. /select on a file selects it;
    // on a folder it shows the parent with the folder selected.
    bool selectMode = false;
    for (const char* prefix : { "/select,", "/e,", "/root," })
        {
        const size_t n = strlen(prefix);
        if (raw.size() >= n && platform::ToLowerAscii(raw.substr(0, n)) == prefix)
            {
            selectMode = prefix[1] == 's';
            raw = raw.substr(n);
            break;
            }
        }
#ifdef _WIN32
    std::string path = NormalizePath(raw);
#else
    std::string path = raw;
#endif
    // Explorer quotes paths it passes along; a shell verb may leave the
    // quotes in.
    if (path.size() >= 2 && path.front() == '"' && path.back() == '"') path = NormalizePath(path.substr(1, path.size() - 2));

    path = NormalizePath(path);

    std::string folder, select;
    if (!path.empty() && platform::IsDirectory(path) && !(selectMode && !IsDriveRoot(path)))
        {
        folder = path;
        }
    else if (!path.empty() && platform::PathExists(path))
        {
        folder = ParentPath(path);
        select = PathName(path);
        // A file the viewer shows opens in it too, beside its folder: what
        // the desktop asks for when Davesplorer is the PDF, Markdown or
        // text handler. /select only ever selects.
        const size_t dot = select.find_last_of('.');
        const bool opensHere = dot != std::string::npos
                                   ? OpensInApp(state.settings, platform::ToLowerAscii(select.substr(dot + 1)))
                                   : state.settings.openTextInApp && text::FileLooksLikeText(path);
        if (!selectMode && opensHere) state.viewOnStart = path;
        }

    // The pinned views stay; the argument takes the place of the rest.
    std::erase_if(state.tabs, [](const Tab& t) { return !t.pinned; });
    OpenTab(state, folder);
    state.active().selectOnLoad = select;
    return !folder.empty();
}

namespace
{

// What the settings file should say about the session as it is now.
void GatherSessionSettings(AppState& state)
{
    if (state.settings.rememberLastPath && !state.tabs.empty())
        state.settings.startPath = state.active().path;
    state.settings.pinnedViews.clear();
    for (const Tab& tab : state.tabs)
        if (tab.pinned) state.settings.pinnedViews.push_back(PinnedView{ tab.id, tab.path, tab.viewMode });
    for (const PinnedView& pin : state.unavailablePins)
        state.settings.pinnedViews.push_back(pin);
    state.settings.programsRoot = state.programViews.empty() ? std::string() : state.programViews.back().root;
}

} // namespace

void SaveAppState(AppState& state)
{
    GatherSessionSettings(state);
    std::string error;
    if (SaveSettings(state.settingsFile, state.settings, error)) state.savedSettingsText = SerializeSettings(state.settings);
}

bool SaveAppStateIfChanged(AppState& state)
{
    const auto now = std::chrono::steady_clock::now();
    if (now < state.settingsCheckAt) return false;
    state.settingsCheckAt = now + std::chrono::milliseconds(500);
    GatherSessionSettings(state);
    std::string text = SerializeSettings(state.settings);
    if (text == state.savedSettingsText) return false;
    std::string error;
    if (!SaveSettings(state.settingsFile, state.settings, error)) return false;
    state.savedSettingsText = std::move(text);
    return true;
}

void SetPinned(AppState& state, int index, bool pinned)
{
    if (index < 0 || index >= (int)state.tabs.size()) return;
    state.tabs[(size_t)index].pinned = pinned;
    SaveAppState(state);
}

int OpenTab(AppState& state, const std::string& path)
{
    Tab tab;
    tab.id = state.nextTabId++;
    tab.viewMode = state.settings.viewMode;
    std::string error;
    if (!NavigateTo(tab, path, error)) NavigateTo(tab, "", error);
    state.tabs.push_back(std::move(tab));
    state.activeTab = (int)state.tabs.size() - 1;
    return state.activeTab;
}

void CloseTab(AppState& state, int index)
{
    if (index < 0 || index >= (int)state.tabs.size()) return;
    if (state.tabs.size() == 1)
        {
        // Explorer closes the window when its last tab goes; so do we.
        state.quitRequested = true;
        return;
        }
    // Nothing is left to receive what the walker is still reading, and the
    // id will be handed to a tab opened later.
    treescan::Cancel(state.tabs[(size_t)index].id);
    foldersize::Cancel(state.tabs[(size_t)index].id);
    state.tabs.erase(state.tabs.begin() + index);
    if (state.activeTab >= (int)state.tabs.size()) state.activeTab = (int)state.tabs.size() - 1;
    else if (state.activeTab > index) --state.activeTab;
}

namespace
{

// How many folders one view has watched: its own and the ones opened in
// it. A fully expanded tree can hold thousands, and a change deep inside
// one is what F5 is for.
constexpr size_t kMaxWatchedPerTab = 64;

// The folders a view shows the contents of, its own first.
void ShownFolders(const Tab& tab, std::vector<std::string>& out)
{
    if (tab.path.empty()) return;   // This PC follows the drive list instead
    out.push_back(tab.path);
    size_t count = 1;
    for (size_t i = 0; i < tab.nodes.size() && i < tab.entries.size() && count < kMaxWatchedPerTab; ++i)
        {
        if (!tab.nodes[i].expanded) continue;
        out.push_back(tab.entries[i].path);
        ++count;
        }
}

// A file saved, downloaded or deleted by another program shows up without
// a refresh. The reload is a quiet one: it must not move a list the user
// is in the middle of reading.
void PumpFolderChanges(AppState& state, std::chrono::steady_clock::time_point now)
{
    if (state.watchPaused)
        {
        // Back from being minimized: what changed meanwhile went unseen.
        state.watchPaused = false;
        for (Tab& tab : state.tabs)
            {
            if (tab.path.empty() || tab.changedOutside) continue;
            tab.changedOutside = true;
            tab.changeReloadAt = now;
            }
        }

    std::vector<std::string> shown;
    for (const Tab& tab : state.tabs) ShownFolders(tab, shown);
    std::sort(shown.begin(), shown.end());
    shown.erase(std::unique(shown.begin(), shown.end()), shown.end());
    if (shown != state.watchedFolders)
        {
        platform::WatchFolders(shown);
        state.watchedFolders = std::move(shown);
        }

    std::vector<std::string> changed;
    platform::TakeChangedFolders(changed);
    if (!changed.empty())
        {
        std::sort(changed.begin(), changed.end());
        std::vector<std::string> mine;
        for (Tab& tab : state.tabs)
            {
            if (tab.changedOutside) continue;
            mine.clear();
            ShownFolders(tab, mine);
            bool hit = false;
            for (const std::string& folder : mine)
                hit = hit || std::binary_search(changed.begin(), changed.end(), folder);
            if (!hit) continue;
            tab.changedOutside = true;
            tab.changeReloadAt = std::max(now + std::chrono::milliseconds(150),
                                          tab.lastChangeReload + std::chrono::milliseconds(1000));
            }
        }

    if (state.holdChangeReloads) return;
    for (Tab& tab : state.tabs)
        {
        if (!tab.changedOutside || now < tab.changeReloadAt) continue;
        tab.changedOutside = false;
        tab.lastChangeReload = now;
        ++state.outsideChanges;
        // A reload already asked for (the user went somewhere, or pressed
        // F5) covers it, and keeps its own manners.
        if (tab.needsReload) continue;
        tab.needsReload = true;
        tab.quietReload = true;
        }
}

} // namespace

void TickAppState(AppState& state)
{
    const auto now = std::chrono::steady_clock::now();
    // Folders read in the background land first, so a view that is filling
    // in never skips a frame behind a reload.
    PumpTreeScan(state);
    PumpProgramScans(state);
    // Before the reloads: a folder is watched from just before it is read,
    // so nothing written in between is missed.
    PumpFolderChanges(state, now);
    for (Tab& tab : state.tabs)
        ReloadIfNeeded(tab, state.settings);

    // A USB disk plugged in after launch shows up without a refresh.
    if (platform::DrivesChanged())
        {
        RefreshDrives(state);
        state.drivesRecheckAt = now + std::chrono::milliseconds(1500);
        }
    else if (state.drivesRecheckAt != std::chrono::steady_clock::time_point{} && now >= state.drivesRecheckAt)
        {
        state.drivesRecheckAt = {};
        RefreshDrives(state);
        }

    state.clipboardHasFiles = platform::ClipboardHasFiles();
    // Someone else wrote the clipboard: the ghosted cut list no longer
    // describes what a paste would do.
    if (!state.clipboard.paths.empty() && platform::ClipboardSequence() != state.clipboardOwnedSeq)
        state.clipboard = Clipboard{};
}

void PauseFolderWatching(AppState& state)
{
    if (state.watchPaused) return;
    state.watchPaused = true;
    state.watchedFolders.clear();
    platform::WatchFolders({});
    // Whatever was noticed and not yet acted on is covered by the re-read
    // on the way back.
    std::vector<std::string> dropped;
    platform::TakeChangedFolders(dropped);
}

void RefreshDrives(AppState& state)
{
    state.drives = platform::GetDrives();
    for (Tab& tab : state.tabs)
        if (tab.path.empty()) tab.needsReload = true;
}

void RefreshAll(AppState& state)
{
    for (Tab& tab : state.tabs)
        tab.needsReload = true;
}

std::string LocationTitle(const AppState& state, const std::string& path)
{
    if (IsDriveRoot(path))
        for (const platform::DriveInfo& d : state.drives)
            if (d.root == path) return d.displayName;
    return PathName(path);
}

} // namespace app
