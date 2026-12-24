#include "platform/FolderWatch.h"

#include <CoreServices/CoreServices.h>
#include <climits>
#include <cstdlib>
#include <dispatch/dispatch.h>
#include <map>
#include <mutex>
#include <set>

namespace platform
{

namespace
{

std::mutex g_mutex;
// FSEvents names a folder by where it really is (/private/tmp for /tmp),
// so each real path leads back to the spellings it was asked for under.
std::map<std::string, std::vector<std::string>> g_watched;
std::set<std::string> g_changed;
std::vector<std::string> g_asked;
FSEventStreamRef g_stream = nullptr;

dispatch_queue_t Queue()
{
    static dispatch_queue_t queue = dispatch_queue_create("davesplorer.folderwatch", DISPATCH_QUEUE_SERIAL);
    return queue;
}

void OnEvents(ConstFSEventStreamRef, void*, size_t count, void* eventPaths,
              const FSEventStreamEventFlags flags[], const FSEventStreamEventId[])
{
    char** paths = static_cast<char**>(eventPaths);
    std::lock_guard<std::mutex> lock(g_mutex);
    for (size_t i = 0; i < count; ++i)
        {
        std::string path = paths[i];
        while (path.size() > 1 && path.back() == '/') path.pop_back();
        // Events were dropped somewhere at or below this folder: anything
        // watched inside it may have changed.
        if (flags[i] & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
                        kFSEventStreamEventFlagKernelDropped))
            {
            const std::string prefix = path == "/" ? path : path + "/";
            for (const auto& [real, asked] : g_watched)
                if (real == path || real.compare(0, prefix.size(), prefix) == 0)
                    g_changed.insert(asked.begin(), asked.end());
            continue;
            }
        // A stream covers everything below its folders; an event names
        // the folder whose own entries changed, and only that one counts.
        const auto it = g_watched.find(path);
        if (it != g_watched.end()) g_changed.insert(it->second.begin(), it->second.end());
        }
}

void StopStream()
{
    if (!g_stream) return;
    FSEventStreamStop(g_stream);
    FSEventStreamInvalidate(g_stream);
    FSEventStreamRelease(g_stream);
    g_stream = nullptr;
}

} // namespace

void WatchFolders(const std::vector<std::string>& paths)
{
    {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (paths == g_asked) return;
    }
    // Outside the lock: a callback already running takes it, and the old
    // stream is gone before the table it reads is replaced.
    StopStream();

    std::map<std::string, std::vector<std::string>> watched;
    for (const std::string& path : paths)
        {
        char real[PATH_MAX];
        if (!realpath(path.c_str(), real)) continue;
        watched[real].push_back(path);
        }

    CFMutableArrayRef roots = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
    for (const auto& entry : watched)
        {
        CFStringRef s = CFStringCreateWithFileSystemRepresentation(kCFAllocatorDefault, entry.first.c_str());
        if (!s) continue;
        CFArrayAppendValue(roots, s);
        CFRelease(s);
        }

    {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_asked = paths;
    g_watched = std::move(watched);
    }

    if (CFArrayGetCount(roots) > 0)
        {
        g_stream = FSEventStreamCreate(kCFAllocatorDefault, &OnEvents, nullptr, roots,
                                       kFSEventStreamEventIdSinceNow, 0.1, kFSEventStreamCreateFlagNoDefer);
        if (g_stream)
            {
            FSEventStreamSetDispatchQueue(g_stream, Queue());
            if (!FSEventStreamStart(g_stream)) StopStream();
            }
        }
    CFRelease(roots);
}

void TakeChangedFolders(std::vector<std::string>& out)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    out.insert(out.end(), g_changed.begin(), g_changed.end());
    g_changed.clear();
}

} // namespace platform
