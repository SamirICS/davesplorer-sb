#include "platform/FileSystem.h"
#include "platform/Strings.h"
#include <gio/gio.h>
#include <algorithm>
#include <filesystem>
#include <ctime>
#include <fstream>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <sys/resource.h>
#include <dirent.h>
#include <linux/fs.h>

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
bool GResult(bool ok, GError* e, std::string& error)
{
    error = e ? e->message : "";
    if (e) g_error_free(e);
    return ok;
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
bool IsElfProgram(const std::string& path)
{
    // A library that can also be run (libc.so.6 prints its version) has an
    // interpreter like any program; its name is what says it is a library.
    const std::string name = fs::path(path).filename().string();
    if ((name.size() > 3 && name.compare(name.size() - 3, 3, ".so") == 0) || name.find(".so.") != std::string::npos)
        return false;
    // Non-blocking, so a FIFO with the execute bit cannot hang the open.
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st{};
    unsigned char h[64] = {};
    const bool regular = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
    const bool header = regular && pread(fd, h, sizeof(h), 0) == (ssize_t)sizeof(h) &&
                        h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F' &&
                        (h[4] == 1 || h[4] == 2) && (h[5] == 1 || h[5] == 2);
    bool program = false;
    if (header)
        {
        const bool wide = h[4] == 2, little = h[5] == 1;
        auto get = [&](const unsigned char* p, int bytes) {
            uint64_t v = 0;
            for (int i = 0; i < bytes; ++i) v |= (uint64_t)p[little ? i : bytes - 1 - i] << (8 * i);
            return v;
        };
        const uint64_t type = get(h + 16, 2);
        if (type == 2) program = true;   // ET_EXEC
        else if (type == 3)              // ET_DYN: a program only with PT_INTERP
            {
            const uint64_t phoff = wide ? get(h + 32, 8) : get(h + 28, 4);
            const uint64_t phentsize = get(h + (wide ? 54 : 42), 2);
            const uint64_t phnum = std::min<uint64_t>(get(h + (wide ? 56 : 44), 2), 256);
            for (uint64_t i = 0; i < phnum && phentsize >= 4 && !program; ++i)
                {
                unsigned char t[4];
                if (pread(fd, t, 4, (off_t)(phoff + i * phentsize)) != 4) break;
                program = get(t, 4) == 3;
                }
            }
        }
    close(fd);
    return program;
}
bool IsProgramFile(const std::string& path) { return IsElfProgram(path); }
bool AppBundleProgram(const std::string&, uint64_t&, int64_t&) { return false; }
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
    closedir(dir);   // closes fd too
    return true;
}
MountKind ClassifyFsType(const std::string& t)
{
    // Disks with a FUSE driver (ntfs-3g, older exfat) mount as "fuseblk";
    // the rest of FUSE is mostly somewhere else on the network.
    static const char* const kLocalFuse[] = { "fuse.gocryptfs", "fuse.encfs", "fuse.cryfs", "fuse.securefs",
                                              "fuse.mergerfs", "fuse.bindfs", "fuse.ntfs-3g", "fuse.exfat" };
    static const char* const kNetwork[] = { "nfs", "nfs4", "cifs", "smb3", "smbfs", "ncpfs", "9p", "afs",
                                            "ceph", "glusterfs", "lustre", "davfs", "coda", "sshfs" };
    static const char* const kPseudo[] = { "proc", "sysfs", "devpts", "devtmpfs", "cgroup", "cgroup2", "debugfs",
                                           "tracefs", "securityfs", "pstore", "bpf", "configfs", "efivarfs",
                                           "autofs", "mqueue", "binfmt_misc", "fusectl", "hugetlbfs",
                                           "rpc_pipefs", "nsfs" };
    for (const char* n : kLocalFuse) if (t == n) return MountKind::Local;
    for (const char* n : kNetwork)   if (t == n) return MountKind::Network;
    for (const char* n : kPseudo)    if (t == n) return MountKind::Pseudo;
    if (t == "fuse" || t.compare(0, 5, "fuse.") == 0) return MountKind::Network;
    return MountKind::Local;
}
MountKind ClassifyMount(const std::string& path)
{
    struct stat st{};
    if (stat(path.c_str(), &st) != 0) return MountKind::Local;
    // mountinfo names the filesystem, which is what tells a FUSE disk from
    // sshfs: "36 35 98:0 /mnt1 /mnt/parent rw - ext3 /dev/root rw".
    const std::string dev = std::to_string(major(st.st_dev)) + ":" + std::to_string(minor(st.st_dev));
    std::ifstream in("/proc/self/mountinfo");
    std::string line;
    while (std::getline(in, line))
        {
        const size_t a = line.find(' '), b = a == std::string::npos ? a : line.find(' ', a + 1);
        const size_t c = b == std::string::npos ? b : line.find(' ', b + 1);
        if (c == std::string::npos || line.compare(b + 1, c - b - 1, dev) != 0) continue;
        const size_t dash = line.find(" - ");
        if (dash == std::string::npos) continue;
        const size_t start = dash + 3, end = line.find(' ', start);
        return ClassifyFsType(line.substr(start, end == std::string::npos ? std::string::npos : end - start));
        }
    // Not a mount point of its own (a btrfs subvolume, say): ask the
    // filesystem for its magic number instead.
    struct statfs sf{};
    if (statfs(path.c_str(), &sf) != 0) return MountKind::Local;
    switch ((unsigned long)sf.f_type)
        {
        case 0x6969: case 0x517B: case 0xFF534D42: case 0xFE534D42: case 0x564C:
        case 0x5346414F: case 0x6B414653: case 0x01021997: case 0x00C36400: case 0x65735546:
            return MountKind::Network;
        case 0x9FA0: case 0x62656572: case 0x1CD1: case 0x27E0EB: case 0x63677270: case 0x64626720:
        case 0x74726163: case 0x73636673: case 0x6165676C: case 0xCAFE4A11: case 0x62656570:
            return MountKind::Pseudo;
        default:
            return MountKind::Local;
        }
}
uint64_t FolderDevice(const std::string& path)
{
    struct stat st{};
    return stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_dev : 0;
}
void LowerCurrentThreadPriority()
{
    const pid_t tid = (pid_t)syscall(SYS_gettid);
    setpriority(PRIO_PROCESS, (id_t)tid, 19);
    // IOPRIO_WHO_PROCESS, IOPRIO_CLASS_IDLE: the disk only when nobody
    // else wants it.
    syscall(SYS_ioprio_set, 1, (int)tid, 3 << 13);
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
        e.isHidden = !e.name.empty() && e.name[0] == '.';
        struct stat st{};
        if (lstat(e.path.c_str(), &st) != 0) continue;
        e.isReparsePoint = S_ISLNK(st.st_mode);
        if (e.isReparsePoint) { struct stat target{}; if (stat(e.path.c_str(), &target) == 0) st = target; }
        e.isDirectory = S_ISDIR(st.st_mode);
        e.isReadOnly = access(e.path.c_str(), W_OK) != 0;
        // A folder's execute bit means "may be entered", not "may be run".
        e.isExecutable = !e.isDirectory && access(e.path.c_str(), X_OK) == 0;
        e.size = e.isDirectory ? 0 : st.st_size;
        e.modified = st.st_mtime;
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
    std::vector<DriveInfo> out;
    auto add = [&](const std::string& path, const std::string& name)
        {
        for (const auto& d : out) if (d.root == path) return;
        DriveInfo d;
        d.root = path; d.letter = path; d.label = name; d.displayName = name; d.typeName = "Filesystem";
        std::error_code ec;
        const auto space = fs::space(path, ec);
        d.ready = !ec;
        if (!ec) { d.totalBytes = space.capacity; d.freeBytes = space.available; }
        out.push_back(std::move(d));
        };
    add("/", "Filesystem (/)");
    // The volume monitor learns of mounts and unmounts over D-Bus, delivered
    // through GLib's default main context. Nothing else runs that loop in an
    // SDL program, so it is drained here; without this the list stays as the
    // first read found it and a drive plugged in later never appears.
    while (g_main_context_iteration(nullptr, FALSE)) {}
    GVolumeMonitor* monitor = g_volume_monitor_get();
    GList* mounts = g_volume_monitor_get_mounts(monitor);
    for (GList* p = mounts; p; p = p->next)
        {
        GFile* root = g_mount_get_root(G_MOUNT(p->data));
        char* path = g_file_get_path(root);
        char* name = g_mount_get_name(G_MOUNT(p->data));
        if (path) add(path, name);
        g_free(path); g_free(name); g_object_unref(root);
        }
    g_list_free_full(mounts, g_object_unref);
    g_object_unref(monitor);
    return out;
}
bool DrivesChanged()
{
    // The kernel flags /proc/self/mountinfo with POLLPRI when the mount
    // table changes, and the poll that reports it also clears it.
    static const int fd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    pollfd p{ fd, POLLPRI, 0 };
    return poll(&p, 1, 0) > 0 && (p.revents & (POLLPRI | POLLERR)) != 0;
}
std::vector<KnownFolder> GetKnownFolders()
{
    std::vector<KnownFolder> out{{KnownFolderKind::Home, "Home", g_get_home_dir()}};
    const KnownFolderKind kinds[] = {KnownFolderKind::Desktop, KnownFolderKind::Documents, KnownFolderKind::Downloads,
        KnownFolderKind::Pictures, KnownFolderKind::Music, KnownFolderKind::Videos};
    const GUserDirectory dirs[] = {G_USER_DIRECTORY_DESKTOP, G_USER_DIRECTORY_DOCUMENTS, G_USER_DIRECTORY_DOWNLOAD,
        G_USER_DIRECTORY_PICTURES, G_USER_DIRECTORY_MUSIC, G_USER_DIRECTORY_VIDEOS};
    const char* names[] = {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"};
    for (size_t i = 0; i < 6; ++i)
        if (const char* path = g_get_user_special_dir(dirs[i]); path && IsDirectory(path))
            out.push_back({kinds[i], names[i], path});
    return out;
}
std::string FileTypeName(const std::string& ext, bool dir)
{
    if (dir) return "File folder";
    if (ext.empty()) return "File";
    const std::string name = "file." + ext;
    char* type = g_content_type_guess(name.c_str(), nullptr, 0, nullptr);
    char* description = g_content_type_get_description(type);
    std::string result = description ? description : ext + " File";
    g_free(description); g_free(type);
    return result;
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
    if (syscall(SYS_renameat2, AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0)
        { error.clear(); return true; }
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
    for (const auto& path : paths)
        {
        GFile* file = g_file_new_for_path(path.c_str());
        GError* e = nullptr;
        bool ok = g_file_trash(file, nullptr, &e);
        g_object_unref(file);
        if (!GResult(ok, e, error)) return false;
        }
    return true;
}
// The freedesktop.org trash GIO writes: files/<name> is the item, and
// info/<name>.trashinfo says where it came from and when. The home trash
// holds absolute paths; a trash at the top of another mount holds paths
// relative to that mount.
bool RestoreFromRecycleBin(const std::string& originalPath, std::string& error)
{
    if (PathExists(originalPath))
        { error = "An item named '" + fs::path(originalPath).filename().string() + "' already exists."; return false; }
    const fs::path parent = fs::path(originalPath).parent_path();
    if (!IsDirectory(parent.string())) { error = "The folder '" + parent.string() + "' no longer exists."; return false; }

    // The mount's top: the highest ancestor still on the parent's device.
    struct stat st{};
    fs::path top = parent;
    if (stat(parent.c_str(), &st) == 0)
        for (fs::path up = top.parent_path(); up != top; up = top.parent_path())
            {
            struct stat upSt{};
            if (stat(up.c_str(), &upSt) != 0 || upSt.st_dev != st.st_dev) break;
            top = up;
            }
    const std::string uid = std::to_string(getuid());
    const std::pair<fs::path, fs::path> trashes[] = {
        { fs::path(g_get_user_data_dir()) / "Trash", {} },
        { top / ".Trash" / uid, top },
        { top / (".Trash-" + uid), top },
    };

    // The newest deletion of that path wins: the same name may have been
    // deleted more than once.
    fs::path bestInfo, bestFile;
    std::string bestDate;
    for (const auto& [trash, base] : trashes)
        {
        std::error_code ec;
        for (fs::directory_iterator it(trash / "info", ec), end; !ec && it != end; it.increment(ec))
            {
            if (it->path().extension() != ".trashinfo") continue;
            std::ifstream in(it->path());
            std::string line, path, date;
            while (std::getline(in, line))
                {
                if (line.rfind("Path=", 0) == 0)
                    {
                    char* raw = g_uri_unescape_string(line.c_str() + 5, nullptr);
                    if (raw) path = raw;
                    g_free(raw);
                    }
                else if (line.rfind("DeletionDate=", 0) == 0) date = line.substr(13);
                }
            if (path.empty()) continue;
            if (path[0] != '/') path = (base / path).string();
            if (path != originalPath || (!bestInfo.empty() && date < bestDate)) continue;
            bestInfo = it->path();
            bestFile = trash / "files" / it->path().stem();
            bestDate = date;
            }
        }
    if (bestInfo.empty() || !PathExists(bestFile.string()))
        { error = "'" + fs::path(originalPath).filename().string() + "' is no longer in the Trash."; return false; }
    if (!RenamePath(bestFile.string(), originalPath, error))
        {
        if (errno != EXDEV) return false;
        std::error_code ec;
        fs::copy(bestFile, originalPath, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
        if (!Result(ec, error)) return false;
        fs::remove_all(bestFile, ec);
        }
    std::error_code ec;
    fs::remove(bestInfo, ec);
    error.clear();
    return true;
}
bool CopyPaths(const std::vector<std::string>& sources, const std::string& dest, bool unique, std::string& error)
{ return Transfer(sources, dest, false, unique, error); }
bool MovePaths(const std::vector<std::string>& sources, const std::string& dest, std::string& error)
{ return Transfer(sources, dest, true, false, error); }
}
