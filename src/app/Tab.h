// One open location: its listing, what is selected, and where it has been.
#pragma once

#include "app/Settings.h"
#include "platform/FileSystem.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace app
{

enum class SortColumn
{
    Name = 0,
    Modified,
    Type,
    Size,
};

struct SortSpec
{
    SortColumn column = SortColumn::Name;
    bool ascending = true;
};

// Where one entry sits in the expanded tree. Parallel to Tab::entries; in
// an ordinary listing every node is depth 0 with no parent, which is what
// all the non-recursive code already assumes.
//
// Children are always appended after their parent, so a child's entry index
// is always greater than its parent's. Several passes rely on that.
struct TreeNode
{
    int  parent = -1;        // entry index of the folder it came from, -1 at the top
    int  depth = 0;
    bool loaded = false;     // its children are in `entries`, open or not
    bool expanded = false;   // and are being shown
    bool pending = false;    // children asked for, not arrived yet
};

struct Tab
{
    int id = 0;                               // stable identity for the interface; indices shift as tabs close
    std::string path;                         // "" is This PC
    bool pinned = false;                      // reopened at the next launch
    bool locked = false;                      // holds its folder: going elsewhere opens another view

    std::vector<platform::FileEntry> entries; // everything the OS reported
    std::vector<std::string> typeNames;       // parallel to entries, shell type names
    std::vector<TreeNode> nodes;              // parallel to entries, where each sits in the tree
    std::vector<int> visible;                 // indices into entries after filter and sort
    std::vector<uint8_t> sizeState;           // parallel to entries: a foldersize::State per folder row
    std::vector<uint8_t> selected;            // parallel to entries
    int focused = -1;                         // entry index with keyboard focus, -1 none
    int anchor = -1;                          // where a shift-range starts

    // Subfolders opened in place. The toolbar toggle walks the whole tree;
    // a row's own arrow opens one level. Both are per-location: navigating
    // away puts the view back to a plain listing.
    bool expandAll = false;
    bool scanning = false;                    // a walk is in flight
    bool scanTruncated = false;               // it stopped at the entry cap

    std::vector<std::string> history;
    int historyIndex = -1;

    std::string filter;                       // search box text
    SortSpec sort;
    ViewMode viewMode = ViewMode::Details;    // starts from the setting; each view can differ
    std::string error;                        // last listing failure, shown in place of the list
    bool needsReload = true;
    // The reload is for a change another program made to the folder: the
    // view stays where it is, with its scroll and the folders opened in it.
    bool quietReload = false;
    std::string selectOnLoad;                 // entry to select once the next listing arrives

    // Rises with every reload so the interface can notice a new listing
    // (scroll to top, forget stale row state) without comparing vectors.
    uint64_t listingGeneration = 0;
    // The listingGeneration a quiet reload produced, so the interface can
    // tell that one apart and leave the scroll alone.
    uint64_t quietGeneration = 0;

    // Something changed in a folder this view shows. The reload waits a
    // moment for the rest of a burst, and for a second since the last one
    // so a folder being written to steadily is not re-read every frame.
    bool changedOutside = false;
    std::chrono::steady_clock::time_point changeReloadAt{};
    std::chrono::steady_clock::time_point lastChangeReload{};

    // Rises whenever a walk is abandoned, which is more often than the
    // listing changes: a folder read on the worker thread carries the token
    // it was asked under, and one that no longer matches is thrown away
    // instead of merged into a tree that has moved on.
    uint64_t scanGeneration = 0;

    // Folder sizes: what foldersize::Version() and which listing the folder
    // rows were last filled from, so a frame where nothing moved costs one
    // comparison. A folder's total goes into its entry's size.
    uint64_t sizesVersion = 0;
    uint64_t sizesListing = 0;
    size_t sizesEntries = 0;
    std::string sizesPath;                    // the folder whose rows were asked for
    bool sizing = false;                      // a folder row is queued or being walked
};

} // namespace app
