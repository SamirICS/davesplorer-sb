// Noticing changes made to folders by other programs, so a view of one
// shows a new file without being asked to refresh.
//
// Asked once per frame, like DrivesChanged: nothing here blocks, and
// nothing calls back into the application.
#pragma once

#include <string>
#include <vector>

namespace platform
{

// The folders to watch from now on, replacing whatever was watched before.
// A folder that cannot be watched (gone, unreadable) is left out silently.
void WatchFolders(const std::vector<std::string>& paths);

// Appends the watched folders in which something was created, removed,
// renamed or written since the last call, spelled as they were given to
// WatchFolders. Only a folder's own entries count, not what is deeper.
// Always nothing on Windows, where F5 is still the way.
void TakeChangedFolders(std::vector<std::string>& out);

} // namespace platform
