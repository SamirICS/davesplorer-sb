#include "platform/FileSystem.h"
#include "platform/Strings.h"
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <filesystem>
#include <ctime>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/resource.h>
#include <dirent.h>
#include <mach-o/loader.h>
#include <mach-o/fat.h>
#include <libkern/OSByteOrder.h>
#include <map>
#include <mutex>

namespace platform
{
namespace fs = std::filesystem;
namespace
{
bool Result(const std::error_code& ec, std::string& error)
{
    error = ec ? ec.message() : "";
    return !ec;
}
bool NSResult(bool ok, NSError* failure, std::string& error)
{
    error = ok ? "" : (failure ? failure.localizedDescription.UTF8String : "The operation failed.");
    return ok;
}
// Where each item this process sent to the Trash landed, newest last, keyed
// by the path it came from. The Finder's own record of that lives in the
// Trash's .DS_Store, which nothing public reads, so undo restores what this
// session trashed.
std::mutex g_trashedMutex;
std::map<std::string, std::vector<std::string>> g_trashed;

NSURL* FileURL(const std::string& path)
{
    NSString* text = [NSString stringWithUTF8String:path.c_str()];
    return text ? [NSURL fileURLWithPath:text] : nil;
}
bool Transfer(const std::vector<std::string>& sources, const std::string& destDir,
              bool move, bool unique, std::string& error)
{
    if (!IsDirectory(destDir)) { error = "The destination is not a folder."; return false; }
    for (const auto& source : sources)
        {
        std::error_code ec;
        const fs::path src(source);
        fs::path dest = fs::path(destDir) / src.filename();
        const auto canonicalSrc = fs::weakly_canonical(src, ec);
        if (!Result(ec, error)) return false;
        const auto canonicalDest = fs::weakly_canonical(destDir, ec);
        if (!Result(ec, error)) return false;
        const auto relative = canonicalDest.lexically_relative(canonicalSrc);
        if (IsDirectory(source) && (relative.empty() || *relative.begin() != ".."))
            { error = "A folder cannot be copied or moved into itself."; return false; }
        if (unique)
            {
            for (int n = 1; fs::exists(fs::symlink_status(dest, ec)); ++n)
                dest = fs::path(destDir) / (src.stem().string() + " - Copy" +
                    (n == 1 ? "" : " (" + std::to_string(n) + ")") + src.extension().string());
            }
        // Never overwrite an existing item, including dangling symbolic links.
        if (fs::exists(fs::symlink_status(dest, ec)))
            { error = "An item named '" + dest.filename().string() + "' already exists."; return false; }
        if (move)
            {
            if (RenamePath(source, dest.string(), error)) continue;
            if (errno != EXDEV) return false;
            }
        ec.clear();
        fs::copy(src, dest, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        if (!Result(ec, error)) return false;
        if (move) { fs::remove_all(src, ec); if (!Result(ec, error)) return false; }
        }
    error.clear();
    return true;
}
}
std::string WinErrorMessage(unsigned long code) { return std::strerror((int)code); }
bool PathExists(const std::string& path)
{
    std::error_code ec;
    return fs::exists(fs::symlink_status(path, ec));
}
bool IsDirectory(const std::string& path)
{
    std::error_code ec;
    return fs::is_directory(path, ec);
}
bool ListDirectory(const std::string& path, std::vector<FileEntry>& out, std::string& error)
{
    out.clear();
    std::error_code ec;
    fs::directory_iterator it(path, ec), end;
    if (!Result(ec, error)) return false;
    for (; it != end; it.increment(ec))
        {
        if (!Result(ec, error)) return false;
        FileEntry e;
        e.path = it->path().string();
        e.name = it->path().filename().string();
        e.nameWide = Utf8ToWide(e.name);
        struct stat st{};
        if (lstat(e.path.c_str(), &st) != 0) continue;
        // A dot name hides an item on every Unix; macOS also has a per-file
        // flag, which is how /Volumes and the Finder's own metadata vanish.
        e.isHidden = (!e.name.empty() && e.name[0] == '.') || (st.st_flags & UF_HIDDEN) != 0;
        e.isReparsePoint = S_ISLNK(st.st_mode);
        if (e.isReparsePoint) { struct stat target{}; if (stat(e.path.c_str(), &target) == 0) st = target; }
        e.isDirectory = S_ISDIR(st.st_mode);
        e.isReadOnly = access(e.path.c_str(), W_OK) != 0;
        e.size = e.isDirectory ? 0 : (uint64_t)st.st_size;
        e.modified = st.st_mtime;
        e.isExecutable = !e.isDirectory && access(e.path.c_str(), X_OK) == 0;
        if (!e.isDirectory)
            {
            e.extension = ToLowerAscii(it->path().extension().string());
            if (!e.extension.empty()) e.extension.erase(0, 1);
            }
        out.push_back(std::move(e));
        }
    return Result(ec, error);
}
std::vector<DriveInfo> GetDrives()
{
    @autoreleasepool
        {
        std::vector<DriveInfo> out;
        auto add = [&](const std::string& path, const std::string& name)
            {
            for (const auto& d : out) if (d.root == path) return;
            DriveInfo d;
            d.root = path; d.letter = path; d.label = name; d.displayName = name; d.typeName = "Volume";
            std::error_code ec;
            const auto space = fs::space(path, ec);
            d.ready = !ec;
            if (!ec) { d.totalBytes = space.capacity; d.freeBytes = space.available; }
            out.push_back(std::move(d));
            };
        auto volumeName = [](NSURL* url, const std::string& fallback)
            {
            NSString* name = nil;
            [url getResourceValue:&name forKey:NSURLVolumeLocalizedNameKey error:nil];
            return name ? std::string(name.UTF8String) : fallback;
            };
        add("/", volumeName([NSURL fileURLWithPath:@"/"], "Filesystem (/)"));
        NSArray<NSURL*>* mounts =
            [NSFileManager.defaultManager mountedVolumeURLsIncludingResourceValuesForKeys:
                @[NSURLVolumeLocalizedNameKey] options:NSVolumeEnumerationSkipHiddenVolumes];
        for (NSURL* url in mounts)
            {
            NSString* path = url.path;
            if (path) add(path.UTF8String, volumeName(url, path.lastPathComponent.UTF8String));
            }
        return out;
        }
}
bool DrivesChanged()
{
    // The mount points, read without waiting on any of them; a change in
    // the list is a volume coming or going.
    struct statfs* mounts = nullptr;
    const int n = getmntinfo(&mounts, MNT_NOWAIT);
    std::string now;
    for (int i = 0; i < n; ++i)
        {
        now += mounts[i].f_mntonname;
        now += '\n';
        }
    static std::string last = now;
    if (now == last) return false;
    last = now;
    return true;
}
std::vector<KnownFolder> GetKnownFolders()
{
    @autoreleasepool
        {
        std::vector<KnownFolder> out{{KnownFolderKind::Home, "Home", NSHomeDirectory().UTF8String}};
        const KnownFolderKind kinds[] = {KnownFolderKind::Desktop, KnownFolderKind::Documents,
            KnownFolderKind::Downloads, KnownFolderKind::Pictures, KnownFolderKind::Music,
            KnownFolderKind::Videos};
        const NSSearchPathDirectory dirs[] = {NSDesktopDirectory, NSDocumentDirectory,
            NSDownloadsDirectory, NSPicturesDirectory, NSMusicDirectory, NSMoviesDirectory};
        const char* names[] = {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Movies"};
        for (size_t i = 0; i < 6; ++i)
            {
            NSArray<NSString*>* found = NSSearchPathForDirectoriesInDomains(dirs[i], NSUserDomainMask, YES);
            if (found.count == 0) continue;
            const std::string path = found.firstObject.UTF8String;
            if (IsDirectory(path)) out.push_back({kinds[i], names[i], path});
            }
        return out;
        }
}
std::string FileTypeName(const std::string& ext, bool dir)
{
    if (dir) return "File folder";
    if (ext.empty()) return "File";
    @autoreleasepool
        {
        NSString* extension = [NSString stringWithUTF8String:ext.c_str()];
        if (extension)
            {
            UTType* type = [UTType typeWithFilenameExtension:extension];
            if (type.localizedDescription) return type.localizedDescription.UTF8String;
            }
        return ToLowerAscii(ext) + " File";
        }
}
std::string FormatDateTime(int64_t ticks)
{
    const time_t value = ticks;
    struct tm local{};
    if (!localtime_r(&value, &local)) return "";
    char buf[128];
    std::strftime(buf, sizeof(buf), "%x %H:%M", &local);
    return buf;
}
bool CreateFolder(const std::string& path, std::string& error)
{
    std::error_code ec;
    if (!fs::create_directory(path, ec) && !ec) ec = std::make_error_code(std::errc::file_exists);
    return Result(ec, error);
}
bool CreateEmptyFile(const std::string& path, std::string& error)
{
    const int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) { error = std::strerror(errno); return false; }
    close(fd); error.clear(); return true;
}
bool RenamePath(const std::string& from, const std::string& to, std::string& error)
{
    // RENAME_EXCL is the atomic "fail if the destination exists" that a
    // plain rename() lacks; Transfer relies on errno surviving the call.
    if (renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) { error.clear(); return true; }
    const int saved = errno;
    error = std::strerror(saved); errno = saved; return false;
}
bool DeletePermanently(const std::vector<std::string>& paths, std::string& error)
{
    for (const auto& path : paths)
        { std::error_code ec; fs::remove_all(path, ec); if (!Result(ec, error)) return false; }
    error.clear(); return true;
}
bool MoveToRecycleBin(const std::vector<std::string>& paths, std::string& error)
{
    @autoreleasepool
        {
        for (const auto& path : paths)
            {
            NSURL* url = FileURL(path);
            if (!url) { error = "Invalid path."; return false; }
            NSError* failure = nil;
            NSURL* landed = nil;
            const bool ok = [NSFileManager.defaultManager trashItemAtURL:url
                                                        resultingItemURL:&landed error:&failure];
            if (!NSResult(ok, failure, error)) return false;
            if (landed.path)
                {
                std::lock_guard lock(g_trashedMutex);
                g_trashed[path].push_back(landed.path.UTF8String);
                }
            }
        return true;
        }
}
bool IsElfProgram(const std::string&) { return false; }

namespace
{
// The Mach-O header at offset in fd is an executable (MH_EXECUTE), not a
// library, bundle, object or debug-symbol file.
bool MachOExecutableAt(int fd, off_t offset)
{
    mach_header h{};
    if (pread(fd, &h, sizeof(h), offset) != (ssize_t)sizeof(h)) return false;
    uint32_t type;
    if (h.magic == MH_MAGIC || h.magic == MH_MAGIC_64) type = h.filetype;
    else if (h.magic == MH_CIGAM || h.magic == MH_CIGAM_64) type = OSSwapInt32(h.filetype);
    else return false;
    return type == MH_EXECUTE;
}
}

bool IsProgramFile(const std::string& path)
{
    // Non-blocking, so a FIFO with the execute bit cannot hang the open.
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st{};
    uint32_t magic = 0;
    bool program = false;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && pread(fd, &magic, 4, 0) == 4)
        {
        if (magic == FAT_CIGAM || magic == FAT_CIGAM_64)
            {
            // A universal binary: the fat header is big-endian. Java class
            // files share its magic but carry a version (45 or more) where
            // the slice count goes, so a sane count is part of the test.
            fat_header fh{};
            if (pread(fd, &fh, sizeof(fh), 0) == (ssize_t)sizeof(fh))
                {
                const uint32_t n = OSSwapBigToHostInt32(fh.nfat_arch);
                if (n >= 1 && n <= 16)
                    {
                    uint64_t offset = 0;
                    if (magic == FAT_CIGAM_64)
                        {
                        fat_arch_64 a{};
                        if (pread(fd, &a, sizeof(a), sizeof(fh)) == (ssize_t)sizeof(a)) offset = OSSwapBigToHostInt64(a.offset);
                        }
                    else
                        {
                        fat_arch a{};
                        if (pread(fd, &a, sizeof(a), sizeof(fh)) == (ssize_t)sizeof(a)) offset = OSSwapBigToHostInt32(a.offset);
                        }
                    program = offset != 0 && MachOExecutableAt(fd, (off_t)offset);
                    }
                }
            }
        else program = MachOExecutableAt(fd, 0);
        }
    close(fd);
    return program;
}

bool AppBundleProgram(const std::string& path, uint64_t& size, int64_t& modified)
{
    if (path.size() < 5 || strcasecmp(path.c_str() + path.size() - 4, ".app") != 0) return false;
    @autoreleasepool
        {
        NSString* text = [NSString stringWithUTF8String:path.c_str()];
        NSBundle* bundle = text ? [NSBundle bundleWithPath:text] : nil;
        NSString* executable = bundle.executablePath;
        if (!executable) return false;
        struct stat st{};
        if (stat(executable.fileSystemRepresentation, &st) != 0 || !S_ISREG(st.st_mode)) return false;
        size = (uint64_t)st.st_size;
        modified = st.st_mtime;
        return true;
        }
}

std::string FolderIdentity(const std::string& path)
{
    struct stat st{};
    if (stat(path.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return {};
    return std::to_string((unsigned long long)st.st_dev) + ":" + std::to_string((unsigned long long)st.st_ino);
}
bool ListSizes(const std::string& path, std::vector<SizeChild>& out)
{
    out.clear();
    const int fd = open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    DIR* dir = fdopendir(fd);
    if (!dir) { close(fd); return false; }
    while (const dirent* d = readdir(dir))
        {
        if (d->d_name[0] == '.' && (d->d_name[1] == '\0' || (d->d_name[1] == '.' && d->d_name[2] == '\0')))
            continue;
        struct stat st{};
        if (fstatat(fd, d->d_name, &st, AT_SYMLINK_NOFOLLOW) != 0) continue;
        SizeChild c;
        c.name = d->d_name;
        c.isLink = S_ISLNK(st.st_mode);
        c.isDirectory = S_ISDIR(st.st_mode);
        c.size = S_ISREG(st.st_mode) ? (uint64_t)st.st_size : 0;
        c.modified = st.st_mtime;
        c.device = (uint64_t)st.st_dev;
        c.inode = (uint64_t)st.st_ino;
        c.links = (uint32_t)st.st_nlink;
        out.push_back(std::move(c));
        }
    closedir(dir);
    return true;
}
MountKind ClassifyMount(const std::string& path)
{
    struct statfs sf{};
    if (statfs(path.c_str(), &sf) != 0) return MountKind::Local;
    if (strcmp(sf.f_fstypename, "devfs") == 0 || strcmp(sf.f_fstypename, "autofs") == 0) return MountKind::Pseudo;
    return (sf.f_flags & MNT_LOCAL) ? MountKind::Local : MountKind::Network;
}
uint64_t FolderDevice(const std::string& path)
{
    struct stat st{};
    return stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_dev : 0;
}
void LowerCurrentThreadPriority()
{
    setpriority(PRIO_DARWIN_THREAD, 0, PRIO_DARWIN_BG);
}
bool RestoreFromRecycleBin(const std::string& originalPath, std::string& error)
{
    if (PathExists(originalPath))
        { error = "An item named '" + fs::path(originalPath).filename().string() + "' already exists."; return false; }
    const fs::path parent = fs::path(originalPath).parent_path();
    if (!IsDirectory(parent.string())) { error = "The folder '" + parent.string() + "' no longer exists."; return false; }

    // The newest deletion of that path that is still in the Trash wins: the
    // same name may have been deleted more than once, and the Trash may have
    // been emptied or the item put back since.
    std::string trashed;
    {
        std::lock_guard lock(g_trashedMutex);
        auto it = g_trashed.find(originalPath);
        while (it != g_trashed.end() && !it->second.empty())
            {
            std::string candidate = std::move(it->second.back());
            it->second.pop_back();
            if (PathExists(candidate)) { trashed = std::move(candidate); break; }
            }
        if (it != g_trashed.end() && it->second.empty()) g_trashed.erase(it);
    }
    if (trashed.empty())
        {
        error = "'" + fs::path(originalPath).filename().string() +
                "' is no longer in the Trash, or was not put there by Davesplorer. Use Put Back in the Finder.";
        return false;
        }
    @autoreleasepool
        {
        NSError* failure = nil;
        const bool ok = [NSFileManager.defaultManager moveItemAtURL:FileURL(trashed)
                                                              toURL:FileURL(originalPath) error:&failure];
        if (!ok)
            {
            // Leave the record so a later attempt can still find it.
            std::lock_guard lock(g_trashedMutex);
            g_trashed[originalPath].push_back(trashed);
            }
        return NSResult(ok, failure, error);
        }
}
bool CopyPaths(const std::vector<std::string>& sources, const std::string& dest, bool unique, std::string& error)
{ return Transfer(sources, dest, false, unique, error); }
bool MovePaths(const std::vector<std::string>& sources, const std::string& dest, std::string& error)
{ return Transfer(sources, dest, true, false, error); }
}
