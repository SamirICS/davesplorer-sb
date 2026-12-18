// User preferences, persisted as key=value lines in settings.ini beside the
// executable.
#pragma once

#include <string>
#include <vector>

namespace app
{

// Slots on the shortcut bar across the top of the window.
inline constexpr int kShortcutSlots = 10;

// How a folder's contents are laid out.
enum class ViewMode
{
    Details = 0,      // the table: name, date, type, size
    Thumbnails = 1,   // a grid of pictures (images) and big icons (everything else)
};

// Thumbnail edge lengths the View menu offers, in unscaled pixels.
inline constexpr int kThumbnailSizes[] = { 64, 96, 128, 192 };

// Saved layout files File > Recent layouts remembers, newest first.
inline constexpr int kRecentLayouts = 8;

// What double-clicking an archive does.
enum class ArchiveDoubleClick
{
    Ask = 0,            // offer to extract it, or open it with its program
    ExtractHere = 1,
    ExtractToFolder = 2,
    Open = 3,           // hand it to the desktop's program for it
};

// A view the user pinned: reopened at the next launch under the same id, so
// imgui.ini docks it back where it sat.
struct PinnedView
{
    int         id = 0;
    std::string path;              // "" is This PC
    ViewMode    viewMode = ViewMode::Details;
};

struct Settings
{
    // One folder per slot; empty string means the slot is unassigned.
    std::vector<std::string> shortcuts = std::vector<std::string>(kShortcutSlots);

    int   themeIndex = 0;
    float uiScale = 1.0f;          // user zoom, independent of monitor DPI
    bool  showHidden = false;
    bool  showExtensions = true;
    bool  showNavPane = true;
    bool  showShortcutBar = true;
    bool  showStatusBar = true;
    bool  showDetailsPane = false;
    bool  showFolderSizes = false; // walk every folder a view shows for its size, in the background
    // Double-click hands every file to its default program unless one of
    // these asks for the built-in viewer instead.
    bool  openImagesInApp = false;    // an image
    bool  openDocumentsInApp = false; // a PDF or Markdown file
    bool  openTextInApp = false;      // a text file: source, scripts, JSON, logs
    ArchiveDoubleClick archiveDoubleClick = ArchiveDoubleClick::Ask;
    bool  extractNested = false;   // go on into archives found inside, each into its own folder
    bool  moveOriginals = false;   // put an archive away once it is unpacked...
    std::string originalsFolder = "zipped-originals";   // ...into a folder of this name beside it
    bool  verticalTabs = false;    // each pane lists its views down its left side instead of in a row on top
    float verticalTabsWidth = 260.0f;   // that column, in unscaled pixels
    std::string fontFamily = "Open Sans";   // the interface face, by name
    float fontSize = 18.0f;        // base text size in pixels, before zoom and DPI
    ViewMode viewMode = ViewMode::Details;   // what a new view starts as
    int   thumbnailSize = 96;      // unscaled pixels, one of kThumbnailSizes
    std::string startPath;         // where the first tab opens; "" is This PC
    bool  rememberLastPath = true;
    bool  restoreSession = true;   // reopen last run's views, splits and tabs at start
    std::string programsRoot;      // the folder of the Programs window open at exit, reopened at start

    std::vector<PinnedView>  pinnedViews;
    std::vector<std::string> recentLayouts;   // newest first, at most kRecentLayouts

    int  windowWidth = 1280;
    int  windowHeight = 800;
    bool windowMaximized = false;
};

bool LoadSettings(const std::string& file, Settings& out);
bool SaveSettings(const std::string& file, const Settings& settings, std::string& error);

// The same parser the file loader uses, exposed so it can be tested.
void ApplySettingLine(Settings& s, const std::string& key, const std::string& value);
std::string SerializeSettings(const Settings& s);

// Puts a layout file at the top of the recent list, or takes it off.
void AddRecentLayout(Settings& s, const std::string& path);
void RemoveRecentLayout(Settings& s, const std::string& path);

} // namespace app
