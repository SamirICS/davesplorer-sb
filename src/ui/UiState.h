// Transient interface state: edit buffers, which dialog is open, tree
// caches. Nothing here is application state; it can be thrown away and the
// app is unchanged.
#pragma once

#include "app/GitRemote.h"
#include "imgui.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace search { class SearchEngine; }

namespace ui
{

// A native file dialog the host should show; the UI only asks for one.
enum class FileDialog
{
    None,
    OpenLayout,
    SaveLayout,
    ExtractDest,   // Extract to...: a folder
};

struct FindFilesState;

enum class Dialog
{
    None,
    About,
    FindFiles,
    NewFolder,
    NewFile,
    Rename,
    Delete,
    Move,
    Undo,
    ExtractChoice,   // double-click on an archive: extract it, or open it?
    Error,
};

// Per-view interface state, keyed by the tab's id. Every open location is
// its own dockable window, so each needs its own address bar mode, scroll
// requests and docking wishes.
struct ViewUi
{
    bool        addressEditing = false;
    bool        addressWantFocus = false;
    std::string addressText;
    bool        searchWantFocus = false;

    uint64_t seenGeneration = 0;   // last listing the table scrolled to top for
    int      scrollToEntry = -1;   // keyboard focus moved off-screen

    // Thumbnail grid geometry from the last draw, for the arrow keys.
    int gridColumns = 1;
    int gridRowsVisible = 1;

    bool    shown = false;         // Begin() has run at least once
    bool    wantFocus = false;     // bring the window (and its dock tab) to front
    ImGuiID dockId = 0;            // where the window sat last frame, 0 when floating
    ImGuiID dockHint = 0;          // dock here on the next Begin (a split just made the node)

    // Rubber-band (lasso) selection: press in empty space and drag a
    // rectangle over rows. Pending until the mouse moves, so a plain click
    // still just clears the selection.
    bool                 lassoPending = false;
    bool                 lassoActive = false;
    bool                 lassoAdditive = false;   // Ctrl/Shift held: add to the existing selection
    ImVec2               lassoAnchor{};           // screen-space press point, at lassoScroll
    ImVec2               lassoScroll{};           // the list's scroll when the anchor was taken
    bool                 lassoScrollKnown = false; // lassoScroll is read on the list's next draw
    float                lassoScrollCarry = 0.0f; // sub-pixel auto-scroll left over between frames
    std::vector<uint8_t> lassoBase;               // selection snapshot when the lasso began
};

// A PDF, Markdown or text file being shown: the document, its textures and
// how it is being looked at. Defined beside the code that draws them.
struct PdfViewUi;
struct MarkdownViewUi;
struct TextViewUi;

// Per-file-view interface state: the decoded image as a texture, and how
// it is being looked at. Keyed by the file view's id.
struct FileViewUi
{
    bool    shown = false;
    bool    wantFocus = false;
    ImGuiID dockId = 0;
    ImGuiID dockHint = 0;

    std::string    loadedPath;       // what `texture` holds; differs from the view's path until loaded
    ImTextureData* texture = nullptr;
    int            width = 0;        // texture size (may be downsampled from the file)
    int            height = 0;
    int            sourceWidth = 0;  // the file's own size
    int            sourceHeight = 0;
    bool           hasAlpha = false; // draw a checkerboard behind it
    uint64_t       fileBytes = 0;
    std::string    error;            // decode failure, shown in place of the image

    bool   fit = true;               // follow the window size (shrink only); false once zoomed by hand
    float  zoom = 1.0f;              // texture pixels to screen pixels
    ImVec2 pan{};                    // image centre offset from the canvas centre, screen pixels

    std::vector<std::string> siblings;   // the folder's images in order, for Previous/Next
    int                      siblingIndex = -1;

    std::shared_ptr<PdfViewUi>      pdf;        // a PDF view's, made on its first draw
    std::shared_ptr<MarkdownViewUi> markdown;   // a Markdown view's, likewise
    std::shared_ptr<TextViewUi>     text;       // a text view's, likewise
};

// Per-Programs-window interface state, keyed by the view's id.
struct ProgramsViewUi
{
    bool    shown = false;
    bool    wantFocus = false;
    ImGuiID dockId = 0;
    ImGuiID dockHint = 0;
    bool    filterWantFocus = false;

    std::string selectedPath;                       // the row last clicked
    // Folders opened or closed by hand, by their path below the root;
    // every other folder follows collapsedByDefault, which Expand all and
    // Collapse all set, so folders a scan is still finding follow suit.
    std::unordered_map<std::string, bool> collapsed;
    bool collapsedByDefault = false;
};

struct UiState
{
    std::unordered_map<int, ViewUi> views;
    ViewUi& view(int tabId) { return views[tabId]; }

    std::unordered_map<int, FileViewUi> fileViews;
    FileViewUi& fileView(int id) { return fileViews[id]; }
    int activeFileView = -1;       // the focused file view's id, -1 when a folder view has focus

    std::unordered_map<int, ProgramsViewUi> programViews;
    ProgramsViewUi& programsView(int id) { return programViews[id]; }

    // View > Split: open a new view beside the given one.
    struct SplitRequest
        {
        int      tabId = -1;
        ImGuiDir dir = ImGuiDir_Right;
        } splitRequest;
    ImGuiID defaultViewDock = 0;   // the dockspace's central node, where new views land

    // File views open on the right of the folder views: the first one
    // splits the active view's node, and later ones join that half as tabs
    // for as long as it is there. A file view waiting for the split is not
    // drawn, so it never flashes up anywhere else first.
    ImGuiID viewerDock = 0;
    int     viewerSplitFor = -1;   // the file view's id, -1 for none

    // Dialogs. `requested` is consumed by the dialog drawer, which lives in
    // the host window so OpenPopup and BeginPopupModal share an ID stack.
    std::shared_ptr<FindFilesState> findFiles;
    std::shared_ptr<search::SearchEngine> searchEngine; // reuse the last snapshot across dialog opens
    Dialog      dialog = Dialog::None;
    bool        dialogRequested = false;
    std::string dialogText;      // name being typed
    std::string dialogMessage;   // error text, delete summary
    std::string dialogTitle;
    int         dialogEntry = -1;
    bool        deletePermanent = false;

    // A move waiting on its confirmation: from a drag, a drop from another
    // program, or pasting a cut. Held here because the drag that asked is
    // over by the time the answer comes.
    std::vector<std::string> moveSources;
    std::string              moveDest;
    bool                     moveFromCut = false;   // empty the clipboard after, as a paste does

    // Archives waiting on an answer: the double-click question, or the
    // folder Extract to... asks for.
    std::vector<std::string> extractArchives;
    bool                     extractRemember = false;   // the question's "Always do this"
    std::string              extractDestChosen;         // the folder dialog's answer, handled next frame
    std::string              extractPassphrase;         // being typed; cleared once handed over
    // Errors and notes from finished extractions, shown together once
    // nothing is extracting any more.
    std::vector<std::string> extractMessages;

    // The history entry the Undo dialog asks about, and its label to make
    // sure it is still that entry when the answer comes.
    size_t      undoIndex = 0;
    std::string undoLabel;

    // Whether the item the context menu is about is in the dash. Asking the
    // desktop costs a GSettings read, so it is asked once as the menu opens
    // rather than every frame it stays open.
    std::string pinQueryPath;
    bool        pinQueryCanPin = false;
    bool        pinQueryPinned = false;
    // Whether the built-in viewer shows it, which for a file with an
    // unknown extension means reading its start; asked the same way.
    bool        viewQueryViewable = false;

    // The git remotes of the folder a context menu is about, read from the
    // repository's files once as the menu opens.
    std::string                 gitQueryPath;
    std::vector<app::GitRemote> gitRemotes;

    // Navigation tree: subfolders per path, filled on first expand; and
    // the AppState::outsideChanges it was last emptied for.
    std::unordered_map<std::string, std::vector<std::string>> treeChildren;
    uint64_t seenOutsideChanges = 0;

    // Drag and drop inside the app: the paths being dragged and the folder
    // under the cursor (last frame's answer, used by the drag tooltip).
    std::vector<std::string> dragPaths;
    std::string dropHoverPath;
    std::string dropHoverPathNext;
    bool        rowDropHovered = false;      // a row took the drop this frame; the background must not
    bool        externalDragRequested = false; // the drag left the window: the host hands it to the desktop
    bool        externalDragCopyOnly = false;  // that drag must not offer a move (Find files results)

    // A drag from another program, as SDL reports it.
    struct ExternalDrop
        {
        bool active = false;
        bool completed = false;
        bool ctrl = false, shift = false;
        std::vector<std::string> paths;
        std::string targetPath;              // folder under the cursor, if any
        bool haveTarget = false;
        } externalDrop;

    float dpiScale = 1.0f;         // from the host each frame
    bool  animating = false;       // something moves without input (a lasso scrolling the list): keep frames coming
    bool  wheelTaken = false;      // a viewer zoomed with Ctrl+wheel this frame: the interface zoom leaves it alone
    bool  resetLayoutRequested = false;
    ImGuiID dockspaceId = 0;       // the main dockspace, for saving its tree

    // Saved layouts. The menus ask for a file dialog, which the host shows;
    // the chosen file comes back as a path to open or to save to, handled
    // at the top of the next frame -- opening rebuilds the dock tree, and
    // DockBuilder calls belong before DockSpace().
    FileDialog  fileDialogRequest = FileDialog::None;
    bool        fileDialogOpen = false;    // one is up; the menu items wait
    std::string layoutToOpen;
    std::string layoutToSave;
    // Last run's views, reopened on the first frame; and what the session
    // file last held, so it is written only when the layout changes.
    std::string sessionToRestore;
    std::string savedSessionText;
    std::chrono::steady_clock::time_point sessionCheckAt{};
    // Vertical tabs: what the pane columns asked for while being drawn,
    // done once every window has been (each would move state.tabs).
    struct PaneNewTab
        {
        std::string path;
        ImGuiID     dockId = 0;
        bool        requested = false;
        } paneNewTab;
    struct PaneMove
        {
        int from = 0;     // tab ids: this one goes...
        int before = 0;   // ...to where this one is
        } paneMove;
    std::vector<ImGuiID>        paneClose;          // window ids
    // Folders a locked view was asked to go to, each opened in a new view
    // beside it once every window has been drawn.
    struct LockedOpen
        {
        std::string path;
        int         fromTab = 0;    // the locked view's tab id
        ImGuiID     dockId = 0;
        std::string select;         // entry to select once it is listed
        };
    std::vector<LockedOpen>     lockedOpens;
    std::unordered_set<ImGuiID> paneFrontPending;   // windows to put in front once docked
    int                         emptyMainPaneFrames = 0;   // how long the main pane has held nothing

    // The Settings window, and its folder-name field: edited here and
    // only copied to the setting while it is a valid name.
    bool        showSettings = false;
    std::string settingsFolderText;
    std::string settingsFolderError;
    bool  showMetrics = false;
    bool  showDemo = false;
};

} // namespace ui
