#include "platform/FolderWatch.h"

// Not written for Windows yet. A directory handle held open for change
// notifications stops the folders above it being renamed, so it wants more
// care than the other two platforms need.

namespace platform
{

void WatchFolders(const std::vector<std::string>&)
{
}

void TakeChangedFolders(std::vector<std::string>&)
{
}

} // namespace platform
