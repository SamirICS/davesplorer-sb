#include "platform/FolderWatch.h"

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <map>
#include <set>
#include <sys/inotify.h>
#include <unistd.h>

namespace platform
{

namespace
{

int g_fd = -1;
// Two spellings of one folder (a link and its target) get the same watch
// descriptor, so each descriptor leads back to every path it was asked for.
std::map<int, std::vector<std::string>> g_watched;
std::set<std::string> g_changed;
std::vector<std::string> g_asked;

// Reads what the kernel has queued into g_changed. The descriptor is
// non-blocking, so this returns as soon as the queue is empty.
void Drain()
{
    if (g_fd < 0) return;
    alignas(inotify_event) char buffer[16384];
    for (;;)
        {
        const ssize_t got = read(g_fd, buffer, sizeof buffer);
        if (got <= 0)
            {
            if (got < 0 && errno == EINTR) continue;
            return;
            }
        for (ssize_t at = 0; at + (ssize_t)sizeof(inotify_event) <= got;)
            {
            inotify_event event;
            std::memcpy(&event, buffer + at, sizeof event);
            at += (ssize_t)sizeof(inotify_event) + (ssize_t)event.len;
            if (event.mask & IN_Q_OVERFLOW)
                {
                // Events were lost: any folder may have changed.
                for (const auto& entry : g_watched)
                    g_changed.insert(entry.second.begin(), entry.second.end());
                continue;
                }
            const auto it = g_watched.find(event.wd);
            if (it != g_watched.end()) g_changed.insert(it->second.begin(), it->second.end());
            }
        }
}

} // namespace

void WatchFolders(const std::vector<std::string>& paths)
{
    if (paths == g_asked) return;
    g_asked = paths;
    if (g_fd < 0) g_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g_fd < 0) return;

    // What is already queued belongs to the old watches; keep it before
    // their descriptors stop meaning anything.
    Drain();
    for (const auto& entry : g_watched) inotify_rm_watch(g_fd, entry.first);
    g_watched.clear();

    const uint32_t mask = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_CLOSE_WRITE | IN_MODIFY |
                          IN_ATTRIB | IN_ONLYDIR;
    for (const std::string& path : paths)
        {
        const int wd = inotify_add_watch(g_fd, path.c_str(), mask);
        if (wd >= 0) g_watched[wd].push_back(path);
        }
}

void TakeChangedFolders(std::vector<std::string>& out)
{
    Drain();
    out.insert(out.end(), g_changed.begin(), g_changed.end());
    g_changed.clear();
}

} // namespace platform
