// Console unit tests for the application layer. No window, no ImGui.
// Exit code is the number of failed checks.

#include "app/AppState.h"
#include "app/Extract.h"
#include "app/FileOps.h"
#include "app/FolderSize.h"
#include "app/Format.h"
#include "app/GitRemote.h"
#include "app/Image.h"
#include "app/Layout.h"
#include "app/Listing.h"
#include "app/Markdown.h"
#include "app/Navigation.h"
#include "app/PathUtil.h"
#include "app/Pdf.h"
#include "app/Selection.h"
#include "app/Settings.h"
#include "app/Shortcuts.h"
#include "app/TextFile.h"
#include "app/TreeScan.h"
#include "platform/Clipboard.h"
#include "platform/FileSystem.h"
#include "platform/FolderWatch.h"
#include "platform/PdfEngine.h"
#include "platform/Shell.h"
#include "platform/Strings.h"
#include "search/SearchEngine.h"
#include "search/Export.h"

#include <chrono>

#include "TestArchive.h"
#include "TestPdf.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include "platform/Shell.h"
#else
#include <unistd.h>
#include <SDL3/SDL.h>
#endif
#ifdef __linux__
#include <gio/gio.h>
#endif
#include <filesystem>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
        {                                                                                            \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
            {                                                                                        \
            ++g_failures;                                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                              \
            }                                                                                        \
        }                                                                                            \
    while (0)

#define CHECK_EQ(a, b)                                                                               \
    do                                                                                               \
        {                                                                                            \
        ++g_checks;                                                                                  \
        if (!((a) == (b)))                                                                           \
            {                                                                                        \
            ++g_failures;                                                                            \
            std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);                       \
            }                                                                                        \
        }                                                                                            \
    while (0)

// A scratch folder under %TEMP% that is removed when the test ends.
struct TempDir
{
    std::string path;
    TempDir(const char* tag)
    {
#ifdef _WIN32
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        path = platform::WideToUtf8(tmp) + "davesplorer_" + tag + "_" + std::to_string(GetCurrentProcessId());
#else
        path = (std::filesystem::temp_directory_path() / ("davesplorer_" + std::string(tag) + "_" + std::to_string(getpid()))).string();
#endif
        std::string error;
        platform::CreateFolder(path, error);
    }
    ~TempDir()
    {
        std::string error;
        platform::DeletePermanently({ path }, error);
    }
    std::string file(const char* name, const char* content = "x")
    {
        const std::string p = app::JoinPath(path, name);
        std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(p.c_str()))) << content;
        return p;
    }
    std::string dir(const char* name)
    {
        const std::string p = app::JoinPath(path, name);
        std::string error;
        platform::CreateFolder(p, error);
        return p;
    }
};

// The clipboard tests use the real clipboard. Whatever text was there is put
// back afterwards; anything else is lost, which is the price of testing the
// real thing.
#ifdef _WIN32
struct ClipboardKeeper
{
    std::wstring text;
    bool hadText = false;
    ClipboardKeeper()
    {
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(nullptr)) return;
        if (HGLOBAL h = GetClipboardData(CF_UNICODETEXT))
            if (const wchar_t* p = (const wchar_t*)GlobalLock(h))
                {
                text = p;
                hadText = true;
                GlobalUnlock(h);
                }
        CloseClipboard();
    }
    ~ClipboardKeeper()
    {
        if (!OpenClipboard(nullptr)) return;
        EmptyClipboard();
        if (hadText)
            {
            const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes))
                {
                memcpy(GlobalLock(h), text.c_str(), bytes);
                GlobalUnlock(h);
                SetClipboardData(CF_UNICODETEXT, h);
                }
            }
        CloseClipboard();
    }
};

#else
struct ClipboardKeeper {};
#endif

void TestPathUtil()
{
    using namespace app;
#ifdef _WIN32
    CHECK_EQ(NormalizePath("c:"), "C:\\");
    CHECK_EQ(NormalizePath("c:/users/dave/"), "C:\\users\\dave");
    CHECK_EQ(NormalizePath("  C:\\x\\\\y\\ "), "C:\\x\\y");
    CHECK_EQ(NormalizePath("C:\\"), "C:\\");
    CHECK_EQ(NormalizePath(""), "");

    CHECK_EQ(ParentPath("C:\\Users\\dave"), "C:\\Users");
    CHECK_EQ(ParentPath("C:\\Users"), "C:\\");
    CHECK_EQ(ParentPath("C:\\"), "");
    CHECK_EQ(ParentPath(""), "");

    CHECK_EQ(PathName("C:\\Users\\dave"), "dave");
    CHECK_EQ(PathName("C:\\"), "C:\\");
    CHECK_EQ(PathName(""), "This PC");

    CHECK_EQ(JoinPath("C:\\", "x"), "C:\\x");
    CHECK_EQ(JoinPath("C:\\a", "x"), "C:\\a\\x");
    CHECK_EQ(JoinPath("", "x"), "x");

    CHECK(IsDriveRoot("D:\\"));
    CHECK(!IsDriveRoot("D:\\x"));

    const std::vector<Crumb> crumbs = Breadcrumbs("C:\\Users\\dave");
    CHECK_EQ(crumbs.size(), (size_t)4);
    CHECK_EQ(crumbs[0].label, "This PC");
    CHECK_EQ(crumbs[0].path, "");
    CHECK_EQ(crumbs[1].label, "C:");
    CHECK_EQ(crumbs[1].path, "C:\\");
    CHECK_EQ(crumbs[2].path, "C:\\Users");
    CHECK_EQ(crumbs[3].path, "C:\\Users\\dave");
    CHECK_EQ(Breadcrumbs("").size(), (size_t)1);

    const std::vector<Crumb> unc = Breadcrumbs("\\\\server\\share\\folder");
    CHECK_EQ(unc.size(), (size_t)3);
    CHECK_EQ(unc[1].path, "\\\\server\\share");
    CHECK_EQ(unc[2].path, "\\\\server\\share\\folder");

    std::string reason;
    CHECK(IsValidFileName("hello.txt", reason));
    CHECK(!IsValidFileName("", reason));
    CHECK(!IsValidFileName("a/b", reason));
    CHECK(!IsValidFileName("a:b", reason));
    CHECK(!IsValidFileName("con", reason));
    CHECK(!IsValidFileName("COM1.txt", reason));
    CHECK(!IsValidFileName("trailing.", reason));
    CHECK(!IsValidFileName("..", reason));
#else
    CHECK_EQ(NormalizePath("/tmp//one/../two/"), "/tmp/two");
    CHECK_EQ(NormalizePath("/tmp/with\\backslash "), "/tmp/with\\backslash ");
    CHECK_EQ(NormalizePath(""), "");
    CHECK_EQ(ParentPath("/home"), "/");
    CHECK_EQ(ParentPath("/"), "");
    CHECK_EQ(PathName("/"), "/");
    CHECK_EQ(JoinPath("/", "home"), "/home");
    CHECK(IsDriveRoot("/"));
    const auto crumbs = Breadcrumbs("/home/dave");
    CHECK_EQ(crumbs.size(), (size_t)4);
    CHECK_EQ(crumbs[1].path, "/");
    CHECK_EQ(crumbs[3].path, "/home/dave");
    std::string reason;
    CHECK(IsValidFileName("con", reason));
    CHECK(IsValidFileName("a:b\\c ", reason));
    CHECK(!IsValidFileName("", reason));
    CHECK(!IsValidFileName("a/b", reason));
    CHECK(!IsValidFileName("..", reason));
    CHECK(!IsValidFileName(std::string("a\0b", 3), reason));
#endif
}

#ifndef _WIN32
void TestUnixFileSystem()
{
    TempDir tmp("unix");
    std::string error;
    const std::string source = tmp.dir("Source");
    // A sibling that differs only in case is a second folder on a
    // case-sensitive filesystem and the very same folder on one that folds
    // case, which APFS does by default; dropping onto it is a no-op there.
    const bool caseSensitive = !platform::PathExists(app::JoinPath(tmp.path, "source"));
    const std::string cased = tmp.dir("source");
    const std::string other = tmp.dir("other");
    const std::string nested = app::JoinPath(source, "nested");
    CHECK(platform::CreateFolder(nested, error));
    const std::string file = tmp.file("café #100% \\ file.txt", "original");
    CHECK(platform::CopyPaths({file}, source, false, error));
    const std::string copied = app::JoinPath(source, app::PathName(file));
    CHECK(!platform::CopyPaths({file}, source, false, error));
    CHECK(!error.empty());
    CHECK(!platform::CreateEmptyFile(file, error));
    const std::string collision = tmp.file("collision.txt", "keep me");
    CHECK(!platform::RenamePath(file, collision, error));
    std::string contents;
    std::getline(std::ifstream(collision), contents);
    CHECK_EQ(contents, "keep me");
    CHECK(platform::PathExists(file));
    CHECK_EQ(app::CanDropOn({source}, cased), caseSensitive);
    CHECK(app::CanDropOn({source}, other));
    CHECK(!app::CanDropOn({source}, nested));
    const std::string alias = app::JoinPath(tmp.path, "alias");
    std::filesystem::create_directory_symlink(nested, alias);
    CHECK(!app::CanDropOn({source}, alias));
    CHECK(!platform::CopyPaths({source}, alias, false, error));
    CHECK(!platform::MovePaths({source}, alias, error));
    CHECK(platform::CopyPaths({source}, other, false, error));
    CHECK(platform::PathExists(app::JoinPath(app::JoinPath(other, "Source"), app::PathName(file))));
    const std::string link = app::JoinPath(tmp.path, "dangling");
    std::filesystem::create_symlink("absent-target", link);
    CHECK(platform::PathExists(link));
    CHECK(!platform::IsDirectory(link));
    CHECK(platform::CopyPaths({link}, other, false, error));
    CHECK(std::filesystem::is_symlink(app::JoinPath(other, "dangling")));
    CHECK(platform::MovePaths({copied}, nested, error));
    CHECK(!platform::PathExists(copied));
    CHECK(platform::PathExists(app::JoinPath(nested, app::PathName(file))));
    CHECK_EQ(platform::WideToUtf8(platform::Utf8ToWide("café 日本語")), "café 日本語");
    CHECK(platform::ContainsNoCase("CAFÉ", "café"));
    CHECK(platform::NaturalCompare(L"file2", L"file10") < 0);
    CHECK(platform::SetClipboardFiles({file}, true, error));
    std::vector<std::string> files;
    bool cut = false;
    CHECK(platform::GetClipboardFiles(files, cut));
    CHECK_EQ(files.size(), (size_t)1);
    if (!files.empty()) CHECK_EQ(files[0], file);
    CHECK(cut);
    const auto sequence = platform::ClipboardSequence();
#ifdef __APPLE__
    // macOS keeps the file list on a pasteboard, which SDL's clipboard does
    // not share; clearing it is what supersedes the list there.
    CHECK(platform::ClearClipboard());
    CHECK(platform::ClipboardSequence() != sequence);
    CHECK(!platform::ClipboardHasFiles());
#else
    CHECK(SDL_SetClipboardText("replacement text"));
    CHECK(platform::ClipboardSequence() != sequence);
    CHECK(!platform::ClipboardHasFiles());
    CHECK(platform::ClearClipboard());
#endif

    app::AppState state;
    const std::string config = tmp.dir("config");
    app::InitAppState(state, tmp.path, config);
    CHECK_EQ(state.settingsFile, app::JoinPath(config, "settings.ini"));
    CHECK_EQ(state.layoutFile, app::JoinPath(config, "imgui.ini"));
    CHECK_EQ(state.exeDir, tmp.path);
}
#endif

#ifdef __APPLE__
// The Programs view on macOS: Mach-O executables and application bundles,
// not scripts, Java classes, debug symbols or what is inside a bundle.
void TestMacProgramScan()
{
    namespace fs = std::filesystem;
    TempDir tmp("macprograms");
    const std::string machO = "/usr/bin/true";   // a universal binary
    CHECK(platform::PathExists(machO));
    auto place = [&](const std::string& rel) {
        const fs::path dest = fs::path(tmp.path) / rel;
        fs::create_directories(dest.parent_path());
        fs::copy_file(machO, dest, fs::copy_options::overwrite_existing);
        fs::permissions(dest, fs::perms::owner_all);
        return dest.string();
    };
    const std::string tool = place("proj/build/tool");
    place("proj/build/tool.dSYM/Contents/Resources/DWARF/tool");
    place("proj/build/Viewer.app/Contents/MacOS/Viewer");
    tmp.file("proj/build/Viewer.app/Contents/Info.plist",
             "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>"
             "<key>CFBundleExecutable</key><string>Viewer</string>"
             "<key>CFBundlePackageType</key><string>APPL</string></dict></plist>\n");
    const std::string bundle = app::JoinPath(tmp.path, "proj/build/Viewer.app");
    const std::string script = tmp.file("proj/run.sh", "#!/bin/sh\necho hi\n");
    fs::permissions(script, fs::perms::owner_all);
    // A Java class file shares a universal binary's magic number.
    const std::string java = tmp.file("proj/Main.class", "\xca\xfe\xba\xbe\x00\x00\x00\x34 padding padding padding");
    fs::permissions(java, fs::perms::owner_all);

    CHECK(platform::IsProgramFile(tool));
    CHECK(!platform::IsProgramFile(script));
    CHECK(!platform::IsProgramFile(java));
    CHECK(!platform::IsProgramFile(app::JoinPath(tmp.path, "proj")));
    uint64_t size = 0;
    int64_t modified = 0;
    CHECK(platform::AppBundleProgram(bundle, size, modified));
    CHECK(size > 0 && modified > 0);
    CHECK(!platform::AppBundleProgram(app::JoinPath(tmp.path, "proj/build"), size, modified));

    std::vector<platform::FileEntry> entries;
    std::string error;
    CHECK(platform::ListDirectory(app::JoinPath(tmp.path, "proj/build"), entries, error));
    for (const platform::FileEntry& e : entries)
        if (e.name == "tool") CHECK(e.isExecutable);

    app::AppState state;
    CHECK_EQ(app::OpenProgramsView(state, tmp.path), 0);
    for (int i = 0; i < 4000 && state.programViews[0].scanning; ++i)
        {
        app::TickAppState(state);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    const app::ProgramsView& view = state.programViews[0];
    CHECK(!view.scanning);
    CHECK_EQ(view.programs.size(), (size_t)2);
    bool sawTool = false, sawBundle = false;
    for (const app::Program& p : view.programs)
        {
        if (p.path == tool) sawTool = true;
        if (p.path == bundle) { sawBundle = true; CHECK_EQ(p.name, "Viewer.app"); CHECK(p.size > 0); }
        }
    CHECK(sawTool);
    CHECK(sawBundle);
    app::CloseProgramsView(state, 0);
}
#endif

#ifdef __linux__
void TestLinuxExecutables()
{
    TempDir tmp("exec");
    std::string error;
    const std::string plain  = tmp.file("notes.txt", "just text");
    const std::string folder = tmp.dir("folder");
    // A program that leaves proof of where it ran.
    const std::string program = tmp.file("program", "#!/bin/sh\npwd -P > ran.txt\n");
    std::filesystem::permissions(program, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);

    std::vector<platform::FileEntry> entries;
    CHECK(platform::ListDirectory(tmp.path, entries, error));
    int programs = 0;
    for (const platform::FileEntry& e : entries)
        {
        if (e.isExecutable) ++programs;
        if (e.path == program) CHECK(e.isExecutable);
        // Plain text is not a program, and neither is a folder, which
        // carries the execute bit only to say it may be entered.
        if (e.path == plain || e.path == folder) CHECK(!e.isExecutable);
        }
    CHECK_EQ(programs, 1);

    // Started in the folder it was given, not in this process's own.
    CHECK(platform::RunExecutable(program, folder, error));
    const std::string marker = app::JoinPath(folder, "ran.txt");
    for (int i = 0; i < 400 && !platform::PathExists(marker); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    std::string ranIn;
    std::getline(std::ifstream(marker), ranIn);
    CHECK_EQ(ranIn, std::filesystem::canonical(folder).string());

    // Nothing to run: a message comes back, and nothing is handed to a shell.
    CHECK(!platform::RunExecutable(plain, tmp.path, error));
    CHECK(!error.empty());
}

// The Programs view's walk: compiled programs only, the noise skipped, and
// grouped by project with the newest build first.
void TestProgramScan()
{
    namespace fs = std::filesystem;
    TempDir tmp("programs");
    std::string error;
    // A real program and a real library to copy, so the ELF check sees
    // what a build produces.
    const std::string elf = "/usr/bin/true";
    std::string lib;
    for (const char* candidate : { "/lib/x86_64-linux-gnu/libz.so.1", "/usr/lib/x86_64-linux-gnu/libz.so.1",
                                   "/lib/aarch64-linux-gnu/libz.so.1", "/usr/lib/libz.so.1", "/usr/lib64/libz.so.1" })
        if (platform::PathExists(candidate)) lib = candidate;
    CHECK(platform::PathExists(elf));
    auto place = [&](const std::string& rel, const std::string& from, bool executable) {
        const fs::path dest = fs::path(tmp.path) / rel;
        fs::create_directories(dest.parent_path());
        fs::copy_file(from, dest, fs::copy_options::overwrite_existing);
        fs::permissions(dest, fs::perms::owner_read | fs::perms::owner_write |
                                  (executable ? fs::perms::owner_exec : fs::perms::none));
        return dest.string();
    };
    const std::string app = place("projA/build/stage/app", elf, true);
    const std::string tool = place("projB/out/tool", elf, true);
    const std::string top = place("toplevel", elf, true);
    place("projA/build/CMakeFiles/3.28/CompilerIdC/a.out", elf, true);   // CMake's scratch
    place("projA/build/_deps/sdl3-build/testprog", elf, true);           // someone else's tests
    place("projA/.git/hooks/hook", elf, true);                           // hidden
    place("projA/node_modules/x/bin", elf, true);
    // Cargo: the program beside its profile's lock, its hashed copies and
    // build scripts in deps and build.
    const std::string cargo = place("projC/target/release/cli", elf, true);
    tmp.file("projC/target/release/.cargo-lock", "");
    place("projC/target/release/deps/cli-0123456789abcdef", elf, true);
    place("projC/target/release/build/cli-0123456789abcdef/build-script-build", elf, true);
    const std::string example = place("projC/target/release/examples/demo", elf, true);
    place("projC/target/release/examples/demo-0123456789abcdef", elf, true);
    const std::string notExecutable = place("projA/data/copy", elf, false);
    const std::string script = tmp.file("projA/run.sh", "#!/bin/sh\necho hi\n");
    fs::permissions(script, fs::perms::owner_exec, fs::perm_options::add);
    fs::create_directory_symlink(fs::path(tmp.path) / "projA", fs::path(tmp.path) / "projA/loop");
    fs::create_symlink(app, fs::path(tmp.path) / "projB/app-link");
    // A build folder linked to another disk is walked, under the link's
    // path; a link to a folder already in the tree adds nothing.
    TempDir elsewhere("programs-elsewhere");
    const fs::path linkedTarget = fs::path(elsewhere.path) / "vspyai";
    fs::create_directories(linkedTarget);
    fs::copy_file(elf, linkedTarget / "linked-app");
    fs::permissions(linkedTarget / "linked-app", fs::perms::owner_all);
    fs::create_directory_symlink(linkedTarget, fs::path(tmp.path) / "projB/build");
    const std::string linkedApp = (fs::path(tmp.path) / "projB/build/linked-app").string();
    fs::create_directory_symlink(fs::path(tmp.path) / "projA/build/stage", fs::path(tmp.path) / "projB/stage-link");

    // The ELF check on its own.
    CHECK(platform::IsElfProgram(app));
    CHECK(!platform::IsElfProgram(script));
    CHECK(!platform::IsElfProgram(app::JoinPath(tmp.path, "projA")));
    if (!lib.empty())
        {
        // A library is not a program, by its name or, renamed, by having
        // no interpreter.
        CHECK(!platform::IsElfProgram(place("projA/lib/libz.so.1", lib, true)));
        CHECK(!platform::IsElfProgram(place("projA/lib/zlib-renamed", lib, true)));
        }

    // projB was built last.
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(app, now - std::chrono::hours(48));
    fs::last_write_time(top, now - std::chrono::hours(72));
    fs::last_write_time(tool, now - std::chrono::hours(1));
    fs::last_write_time(linkedApp, now - std::chrono::hours(2));
    fs::last_write_time(cargo, now - std::chrono::hours(24));
    fs::last_write_time(example, now - std::chrono::hours(30));

    CHECK(app::SkipFolderForPrograms("CMakeFiles"));
    CHECK(app::SkipFolderForPrograms("_deps"));
    CHECK(!app::SkipFolderForPrograms("build"));
    CHECK(!app::SkipFolderForPrograms("deps"));
    CHECK(app::SkipFolderForPrograms("deps", true));

    app::AppState state;
    CHECK_EQ(app::OpenProgramsView(state, tmp.path), 0);
    CHECK_EQ(app::OpenProgramsView(state, tmp.path), 0);   // the same folder: the same view
    CHECK(state.programViews[0].scanning);
    for (int i = 0; i < 4000 && state.programViews[0].scanning; ++i)
        {
        app::TickAppState(state);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    const app::ProgramsView& view = state.programViews[0];
    CHECK(!view.scanning);
    CHECK(!view.truncated);
    CHECK(view.folders > 5);
    CHECK_EQ(view.programs.size(), (size_t)6);
    for (const app::Program& p : view.programs)
        {
        if (p.path == app)
            {
            CHECK_EQ(p.project, "projA");
            CHECK_EQ(p.relDir, "build/stage");
            CHECK_EQ(p.name, "app");
            }
        if (p.path == tool) CHECK_EQ(p.relDir, "out");
        if (p.path == linkedApp) CHECK_EQ(p.relDir, "build");
        CHECK(p.path.find("stage-link") == std::string::npos);
        if (p.path == cargo) CHECK_EQ(p.relDir, "target/release");
        if (p.path == example) CHECK_EQ(p.relDir, "target/release/examples");
        if (p.path == top) CHECK_EQ(p.project, "");
        CHECK(p.path != notExecutable);
        }

    // The tree: projects newest build first, the root's own program after
    // them, and single-folder runs below a project compacted into one.
    const std::vector<app::ProgramNode> tree = app::BuildProgramTree(view.programs, "");
    auto nodeAt = [&](int n) -> const app::ProgramNode& { return tree[(size_t)n]; };
    CHECK_EQ(tree[0].count, (size_t)6);
    CHECK_EQ(tree[0].folders.size(), (size_t)3);
    CHECK_EQ(tree[0].programs.size(), (size_t)1);
    if (tree[0].folders.size() == 3 && tree[0].programs.size() == 1)
        {
        CHECK_EQ(nodeAt(tree[0].folders[0]).name, "projB");
        CHECK_EQ(nodeAt(tree[0].folders[1]).name, "projC");
        CHECK_EQ(nodeAt(tree[0].folders[2]).name, "projA");
        CHECK_EQ(view.programs[(size_t)tree[0].programs[0]].path, top);

        // projA/build/stage/app: build holds only stage, so they are one node.
        const app::ProgramNode& projA = nodeAt(tree[0].folders[2]);
        CHECK_EQ(projA.folders.size(), (size_t)1);
        if (projA.folders.size() == 1)
            {
            const app::ProgramNode& stageNode = nodeAt(projA.folders[0]);
            CHECK_EQ(stageNode.name, "build/stage");
            CHECK_EQ(stageNode.key, "projA/build/stage");
            CHECK_EQ(stageNode.programs.size(), (size_t)1);
            }

        // projC/target/release holds cli and the examples folder: the run
        // stops there, since release has a program of its own.
        const app::ProgramNode& projC = nodeAt(tree[0].folders[1]);
        CHECK_EQ(projC.count, (size_t)2);
        if (projC.folders.size() == 1)
            {
            const app::ProgramNode& release = nodeAt(projC.folders[0]);
            CHECK_EQ(release.name, "target/release");
            CHECK_EQ(release.programs.size(), (size_t)1);
            CHECK_EQ(release.folders.size(), (size_t)1);
            if (release.folders.size() == 1) CHECK_EQ(nodeAt(release.folders[0]).name, "examples");
            }
        }
    // The search looks at the path, not only the name, and ignores case.
    const std::vector<app::ProgramNode> stage = app::BuildProgramTree(view.programs, "STAGE");
    CHECK_EQ(stage[0].count, (size_t)1);
    CHECK_EQ(stage[0].folders.size(), (size_t)1);
    if (stage[0].folders.size() == 1) CHECK_EQ(stage[(size_t)stage[0].folders[0]].name, "projA");
    CHECK_EQ(app::BuildProgramTree(view.programs, "nothing-like-this")[0].count, (size_t)0);

    // A rescan starts over and finds the same.
    app::RescanPrograms(state.programViews[0]);
    CHECK(state.programViews[0].programs.empty());
    for (int i = 0; i < 4000 && state.programViews[0].scanning; ++i)
        {
        app::TickAppState(state);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    CHECK_EQ(state.programViews[0].programs.size(), (size_t)6);
    app::CloseProgramsView(state, 0);
    CHECK(state.programViews.empty());
}

// How many times the dash holds this id. Safe to call only once
// CanPinApplications() has said the schema is there: g_settings_new aborts
// the process when it is not.
int FavoriteCount(const std::string& id)
{
    GSettings* settings = g_settings_new("org.gnome.shell");
    gchar** raw = g_settings_get_strv(settings, "favorite-apps");
    int found = 0;
    for (gchar** p = raw; p && *p; ++p)
        if (id == *p) ++found;
    g_strfreev(raw);
    g_object_unref(settings);
    return found;
}

#endif

std::string ReadAll(const std::filesystem::path& p)
{
    std::ifstream in(p);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
#ifdef __linux__

// These pin and unpin for real. CMake hands the test process a memory
// GSettings backend and a private XDG_DATA_HOME so that "for real" is never
// the developer's own dash; run straight from a shell without them, the test
// steps aside rather than rewriting somebody's desktop.
void TestLinuxDashPinning()
{
    const char* backend = std::getenv("GSETTINGS_BACKEND");
    const char* dataHome = std::getenv("XDG_DATA_HOME");
    if (!backend || std::string(backend) != "memory" || !dataHome)
        {
        std::printf("TestLinuxDashPinning skipped: needs GSETTINGS_BACKEND=memory and XDG_DATA_HOME (run it under ctest)\n");
        return;
        }
    if (!platform::CanPinApplications())
        {
        std::printf("TestLinuxDashPinning skipped: no writable org.gnome.shell favorite-apps here\n");
        return;
        }

    const std::filesystem::path apps = std::filesystem::path(dataHome) / "applications";
    std::filesystem::create_directories(apps);
    TempDir tmp("pin");
    std::string error;

    // A plain program has no launcher, so pinning has to write one. The name
    // has a space in it, which is where the quoting matters.
    const std::string program = tmp.file("my tool", "#!/bin/sh\n:\n");
    std::filesystem::permissions(program, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
    CHECK(!platform::IsPinned(program));
    CHECK(platform::PinApplication(program, error));
    CHECK(error.empty());
    CHECK(platform::IsPinned(program));

    // Named for us, not for the program alone: pinning a binary called
    // "code" must not come out as the real code.desktop.
    const std::filesystem::path generated = apps / "davesplorer-my-tool.desktop";
    CHECK(std::filesystem::exists(generated));
    const std::string launcher = ReadAll(generated);
    // Quoted, or a path with a space is read as two arguments.
    CHECK(launcher.find("Exec=\"" + program + "\"") != std::string::npos);
    CHECK(launcher.find("X-Davesplorer-Generated=true") != std::string::npos);

    // Pinning what is already pinned is not an error and leaves one entry.
    CHECK(platform::PinApplication(program, error));
    CHECK_EQ(FavoriteCount("davesplorer-my-tool.desktop"), 1);

    CHECK(platform::UnpinApplication(program, error));
    CHECK(!platform::IsPinned(program));
    CHECK_EQ(FavoriteCount("davesplorer-my-tool.desktop"), 0);
    // The launcher stays behind: re-pinning is then immediate, and nothing
    // the user may have edited is deleted for them.
    CHECK(std::filesystem::exists(generated));

    // A launcher already where the desktop looks pins under its own id, and
    // nothing is copied anywhere.
    const std::filesystem::path installed = apps / "already-here.desktop";
    { std::ofstream(installed) << "[Desktop Entry]\nType=Application\nName=Here\nExec=/bin/true\n"; }
    CHECK(platform::PinApplication(installed.string(), error));
    CHECK(platform::IsPinned(installed.string()));
    CHECK_EQ(FavoriteCount("already-here.desktop"), 1);

    // A launcher from anywhere else is installed first, under a name the
    // shell can look up.
    const std::string loose = tmp.file("loose app.desktop", "[Desktop Entry]\nType=Application\nName=Loose\nExec=/bin/true\n");
    CHECK(platform::PinApplication(loose, error));
    CHECK(std::filesystem::exists(apps / "loose-app.desktop"));
    CHECK_EQ(FavoriteCount("loose-app.desktop"), 1);

    // An installed application that happens to share the name is not ours to
    // overwrite: the pin fails and says so, and the file is left alone.
    const std::string other = tmp.dir("other");
    const std::filesystem::path clash = std::filesystem::path(other) / "already-here.desktop";
    { std::ofstream(clash) << "[Desktop Entry]\nType=Application\nName=Different\nExec=/bin/false\n"; }
    CHECK(!platform::PinApplication(clash.string(), error));
    CHECK(!error.empty());
    CHECK(ReadAll(installed).find("Exec=/bin/true") != std::string::npos);
}
#endif

void TestFormat()
{
    using namespace app;
    CHECK_EQ(WithThousands(0), "0");
    CHECK_EQ(WithThousands(999), "999");
    CHECK_EQ(WithThousands(1000), "1,000");
    CHECK_EQ(WithThousands(1234567), "1,234,567");

    CHECK_EQ(SizeInKB(0), "0 KB");
    CHECK_EQ(SizeInKB(1), "1 KB");
    CHECK_EQ(SizeInKB(1024), "1 KB");
    CHECK_EQ(SizeInKB(1025), "2 KB");
    CHECK_EQ(SizeInKB(2048 * 1024), "2,048 KB");

    CHECK_EQ(HumanSize(0), "0 bytes");
    CHECK_EQ(HumanSize(1), "1 byte");
    CHECK_EQ(HumanSize(512), "512 bytes");
    CHECK_EQ(HumanSize(1536), "1.50 KB");
    CHECK_EQ(HumanSize(15 * 1024 * 1024 + 300 * 1024), "15.3 MB");
    CHECK_EQ(HumanSize(200ull * 1024 * 1024 * 1024), "200 GB");
}

void TestSettings()
{
    app::Settings s;
    s.themeIndex = 2;
    s.uiScale = 1.3f;
    s.showHidden = true;
    s.startPath = "C:\\Users";
    s.windowWidth = 1000;
    s.archiveDoubleClick = app::ArchiveDoubleClick::ExtractToFolder;
    s.moveOriginals = true;
    s.extractNested = true;
    s.originalsFolder = "old zips";
    s.verticalTabs = true;
    s.verticalTabsWidth = 240.0f;
    s.fontFamily = "Noto Sans";
    s.fontSize = 22.0f;
    s.restoreSession = false;
    s.showFolderSizes = true;

    app::Settings back;
    const std::string text = app::SerializeSettings(s);
    size_t pos = 0;
    while (pos < text.size())
        {
        const size_t nl = text.find('\n', pos);
        const std::string line = text.substr(pos, nl - pos);
        const size_t eq = line.find('=');
        if (eq != std::string::npos) app::ApplySettingLine(back, line.substr(0, eq), line.substr(eq + 1));
        pos = nl + 1;
        }
    CHECK(back.showFolderSizes);
    CHECK(!app::Settings{}.showFolderSizes);   // off until asked for
    CHECK_EQ(back.themeIndex, 2);
    CHECK(back.uiScale > 1.29f && back.uiScale < 1.31f);
    CHECK(back.showHidden);
    CHECK_EQ(back.startPath, "C:\\Users");
    CHECK_EQ(back.windowWidth, 1000);
    CHECK(back.archiveDoubleClick == app::ArchiveDoubleClick::ExtractToFolder);
    CHECK(back.moveOriginals);
    CHECK(back.extractNested);
    CHECK_EQ(back.originalsFolder, std::string("old zips"));
    CHECK(back.verticalTabs);
    CHECK(back.verticalTabsWidth > 239.0f && back.verticalTabsWidth < 241.0f);
    CHECK_EQ(back.fontFamily, std::string("Noto Sans"));
    CHECK_EQ(back.fontSize, 22.0f);
    CHECK(!back.restoreSession);
    CHECK(app::Settings{}.restoreSession);   // on unless turned off
    app::ApplySettingLine(back, "font_size", "200");   // out of range: the default
    CHECK_EQ(back.fontSize, 18.0f);
    app::ApplySettingLine(back, "vertical_tabs_width", "190");   // the old default reads as the new one
    CHECK_EQ(back.verticalTabsWidth, 260.0f);
    app::ApplySettingLine(back, "originals_folder", "a/b");   // not a name: ignored
    CHECK_EQ(back.originalsFolder, std::string("old zips"));

    // Garbage in the file must not produce an unusable interface.
    app::ApplySettingLine(back, "ui_scale", "0");
    CHECK_EQ(back.uiScale, 1.0f);
    app::ApplySettingLine(back, "ui_scale", "abc");
    CHECK_EQ(back.uiScale, 1.0f);
    app::ApplySettingLine(back, "window_width", "10");
    CHECK_EQ(back.windowWidth, 400);
    app::ApplySettingLine(back, "archive_double_click", "9");
    CHECK(back.archiveDoubleClick == app::ArchiveDoubleClick::Ask);
}

void TestNavigationAndListing()
{
    TempDir tmp("nav");
    tmp.file("alpha.txt", "aaaa");
    tmp.file("Beta.md", "bb");
    tmp.file("gamma.png", "ggggggg");
    tmp.file("file10.txt");
    tmp.file("file2.txt");
    tmp.dir("sub");
    tmp.dir("Another");

    app::Settings settings;
    app::Tab tab;
    std::string error;
    CHECK(app::NavigateTo(tab, tmp.path, error));
    CHECK_EQ(tab.path, tmp.path);
    CHECK(!app::CanGoBack(tab));
    CHECK(app::CanGoUp(tab));

    app::ReloadIfNeeded(tab, settings);
    CHECK_EQ(tab.entries.size(), (size_t)7);
    CHECK_EQ(tab.visible.size(), (size_t)7);
    // Folders first, natural order within each group.
    CHECK(tab.entries[(size_t)tab.visible[0]].isDirectory);
    CHECK(tab.entries[(size_t)tab.visible[1]].isDirectory);
    CHECK_EQ(tab.entries[(size_t)tab.visible[0]].name, "Another");
    CHECK_EQ(tab.entries[(size_t)tab.visible[1]].name, "sub");
    CHECK_EQ(tab.entries[(size_t)tab.visible[2]].name, "alpha.txt");
    CHECK_EQ(tab.entries[(size_t)tab.visible[3]].name, "Beta.md");
    CHECK_EQ(tab.entries[(size_t)tab.visible[4]].name, "file2.txt");
    CHECK_EQ(tab.entries[(size_t)tab.visible[5]].name, "file10.txt");
    CHECK_EQ(tab.entries[(size_t)tab.visible[6]].name, "gamma.png");

    // Type names come from the shell; folders are always "File folder".
    CHECK_EQ(tab.typeNames[(size_t)tab.visible[0]], "File folder");
    CHECK(!tab.typeNames[(size_t)tab.visible[2]].empty());

    // Sort by size descending: folders still first, then biggest file.
    tab.sort.column = app::SortColumn::Size;
    tab.sort.ascending = false;
    app::ApplyView(tab, settings);
    CHECK(tab.entries[(size_t)tab.visible[0]].isDirectory);
    CHECK_EQ(tab.entries[(size_t)tab.visible[2]].name, "gamma.png");

    // Filter is case-insensitive.
    tab.sort = app::SortSpec{};
    tab.filter = "BETA";
    app::ApplyView(tab, settings);
    CHECK_EQ(tab.visible.size(), (size_t)1);
    CHECK_EQ(tab.entries[(size_t)tab.visible[0]].name, "Beta.md");
    tab.filter.clear();
    app::ApplyView(tab, settings);

    // Navigate into a subfolder and back.
    const std::string sub = app::JoinPath(tmp.path, "sub");
    CHECK(app::NavigateTo(tab, sub, error));
    CHECK(app::CanGoBack(tab));
    app::ReloadIfNeeded(tab, settings);
    CHECK_EQ(tab.entries.size(), (size_t)0);
    app::GoBack(tab);
    CHECK_EQ(tab.path, tmp.path);
    CHECK(app::CanGoForward(tab));
    app::GoForward(tab);
    CHECK_EQ(tab.path, sub);
    app::GoUp(tab);
    CHECK_EQ(tab.path, tmp.path);
    // Going somewhere new discards the forward branch.
    CHECK(!app::CanGoForward(tab));

    // Bad paths fail with a message and leave the tab alone.
    CHECK(!app::NavigateTo(tab, app::JoinPath(tmp.path, "nope"), error));
    CHECK(!error.empty());
    CHECK_EQ(tab.path, tmp.path);
    CHECK(!app::NavigateTo(tab, app::JoinPath(tmp.path, "alpha.txt"), error));

    // This PC lists drives.
    CHECK(app::NavigateTo(tab, "", error));
    app::ReloadIfNeeded(tab, settings);
    CHECK(!tab.entries.empty());
    CHECK(tab.entries[0].isDirectory);
    CHECK(!app::CanGoUp(tab));

    // Hidden files are excluded unless asked for.
#ifdef _WIN32
    const std::string hidden = tmp.file("hidden.txt");
    SetFileAttributesW(platform::Utf8ToWide(hidden).c_str(), FILE_ATTRIBUTE_HIDDEN);
#else
    tmp.file(".hidden.txt");
#endif
    CHECK(app::NavigateTo(tab, tmp.path, error));
    app::ReloadIfNeeded(tab, settings);
    CHECK_EQ(tab.entries.size(), (size_t)8);
    CHECK_EQ(tab.visible.size(), (size_t)7);
    settings.showHidden = true;
    app::ApplyView(tab, settings);
    CHECK_EQ(tab.visible.size(), (size_t)8);

    // A locked tab refreshes but goes nowhere else; Back, Forward and Up
    // leave it where it is.
    CHECK(app::NavigateTo(tab, sub, error));
    app::GoBack(tab);
    tab.locked = true;
    CHECK(!app::LockedAgainst(tab, tmp.path));
    CHECK(app::LockedAgainst(tab, sub));
    CHECK(app::NavigateTo(tab, tmp.path + "/", error));   // the same folder, spelt differently
    error.clear();
    CHECK(!app::NavigateTo(tab, sub, error));
    CHECK(!error.empty());
    CHECK_EQ(tab.path, tmp.path);
    app::GoForward(tab);
    app::GoUp(tab);
    CHECK_EQ(tab.path, tmp.path);
    tab.locked = false;
    CHECK(!app::LockedAgainst(tab, sub));
    CHECK(app::NavigateTo(tab, sub, error));
    CHECK_EQ(tab.path, sub);
}

void TestSelection()
{
    TempDir tmp("sel");
    for (int i = 0; i < 6; ++i) tmp.file(("f" + std::to_string(i) + ".txt").c_str());
    app::Settings settings;
    app::Tab tab;
    std::string error;
    CHECK(app::NavigateTo(tab, tmp.path, error));
    app::ReloadIfNeeded(tab, settings);
    CHECK_EQ(tab.visible.size(), (size_t)6);

    app::ClickSelect(tab, 1, false, false);
    CHECK_EQ(app::SelectedCount(tab), 1);
    CHECK_EQ(tab.focused, tab.visible[1]);
    app::ClickSelect(tab, 3, true, false);
    CHECK_EQ(app::SelectedCount(tab), 2);
    app::ClickSelect(tab, 3, true, false);   // ctrl again toggles off, anchor stays at 3
    CHECK_EQ(app::SelectedCount(tab), 1);
    app::ClickSelect(tab, 5, false, true);   // shift from anchor 3 to 5
    CHECK_EQ(app::SelectedCount(tab), 3);
    app::ClickSelect(tab, 1, false, false);
    app::ClickSelect(tab, 4, false, true);   // shift from anchor 1 to 4
    CHECK_EQ(app::SelectedCount(tab), 4);
    app::ClickSelect(tab, 0, false, false);
    CHECK_EQ(app::SelectedCount(tab), 1);

    app::MoveFocus(tab, 1, false, false, false);
    CHECK_EQ(tab.focused, tab.visible[1]);
    CHECK_EQ(app::SelectedCount(tab), 1);
    app::MoveFocus(tab, 1, false, true, false);
    CHECK_EQ(app::SelectedCount(tab), 2);
    app::MoveFocus(tab, 1, true, false, false);
    CHECK_EQ(tab.focused, tab.visible[5]);
    app::MoveFocus(tab, 1, false, false, false);   // clamps at the end
    CHECK_EQ(tab.focused, tab.visible[5]);

    app::SelectAll(tab);
    CHECK_EQ(app::SelectedCount(tab), 6);
    CHECK_EQ(app::SelectedPaths(tab).size(), (size_t)6);
    app::InvertSelection(tab);
    CHECK_EQ(app::SelectedCount(tab), 0);
    app::SelectAll(tab);
    CHECK_EQ(app::SelectedBytes(tab), (uint64_t)6);

    // A selection survives a reload of the same folder.
    app::ClearSelection(tab);
    app::ClickSelect(tab, 2, false, false);
    app::Refresh(tab);
    app::ReloadIfNeeded(tab, settings);
    CHECK_EQ(app::SelectedCount(tab), 1);
    CHECK_EQ(tab.entries[(size_t)tab.visible[2]].name, "f2.txt");
    CHECK(tab.selected[(size_t)tab.visible[2]]);
}

void TestFileOps()
{
    TempDir tmp("ops");
    tmp.file("a.txt", "hello");
    app::AppState state;
    state.tabs.emplace_back();
    app::Tab& tab = state.active();
    std::string error;
    CHECK(app::NavigateTo(tab, tmp.path, error));
    app::ReloadIfNeeded(tab, state.settings);

    CHECK_EQ(app::UniqueNewName(tab, "New folder"), "New folder");
    CHECK(app::CreateFolderIn(state, tab, "New folder", error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK_EQ(app::UniqueNewName(tab, "New folder"), "New folder (2)");
    CHECK_EQ(app::UniqueNewName(tab, "a.txt"), "a (2).txt");
    CHECK(!app::CreateFolderIn(state, tab, "bad/name", error));
    CHECK(!error.empty());

    CHECK(app::CreateFileIn(state, tab, "b.txt", error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(platform::PathExists(app::JoinPath(tmp.path, "b.txt")));

    int idx = -1;
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == "a.txt") idx = (int)i;
    CHECK(idx >= 0);
    CHECK(app::RenameEntry(state, tab, idx, "renamed.txt", error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(platform::PathExists(app::JoinPath(tmp.path, "renamed.txt")));
    CHECK(!platform::PathExists(app::JoinPath(tmp.path, "a.txt")));

    // Copy within the same folder makes " - Copy". This goes through the
    // real Windows clipboard, whose previous contents are put back after.
    [[maybe_unused]] ClipboardKeeper keeper;
    app::ClearSelection(tab);
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == "renamed.txt") tab.selected[i] = 1;
    CHECK(app::CopySelection(state, tab, false, error));
    CHECK(app::CanPaste(state, tab));
    CHECK(state.clipboard.paths.size() == 1 && !state.clipboard.cut);
    CHECK(app::Paste(state, tab, error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(platform::PathExists(app::JoinPath(tmp.path, "renamed - Copy.txt")));

    // Cut and paste into the subfolder moves the file and empties the clipboard.
    app::ClearSelection(tab);
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == "renamed - Copy.txt") tab.selected[i] = 1;
    CHECK(app::CopySelection(state, tab, true, error));
    CHECK(state.clipboard.cut);
    CHECK(app::NavigateTo(tab, app::JoinPath(tmp.path, "New folder"), error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(app::Paste(state, tab, error));
    CHECK(!app::CanPaste(state, tab));
    CHECK(!platform::ClipboardHasFiles());
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(platform::PathExists(app::JoinPath(tab.path, "renamed - Copy.txt")));
    CHECK(!platform::PathExists(app::JoinPath(tmp.path, "renamed - Copy.txt")));

    // A file list placed on the clipboard by another program pastes too.
    CHECK(platform::SetClipboardFiles({ app::JoinPath(tmp.path, "renamed.txt") }, false, error));
    app::TickAppState(state);
    CHECK(state.clipboard.paths.empty());   // not ours, so nothing is ghosted
    CHECK(app::CanPaste(state, tab));
    CHECK(app::Paste(state, tab, error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK(platform::PathExists(app::JoinPath(tab.path, "renamed.txt")));
    CHECK(platform::PathExists(app::JoinPath(tmp.path, "renamed.txt")));

    // Permanent delete of the selection.
    app::SelectAll(tab);
    CHECK(app::DeleteSelected(state, tab, true, error));
    app::ReloadIfNeeded(tab, state.settings);
    CHECK_EQ(tab.entries.size(), (size_t)0);

    // Nothing can be created or deleted in This PC.
    CHECK(app::NavigateTo(tab, "", error));
    CHECK(!app::CreateFolderIn(state, tab, "x", error));
    CHECK(!app::DeleteSelected(state, tab, true, error));
}

void TestClipboardAndDrop()
{
    [[maybe_unused]] ClipboardKeeper keeper;
    TempDir tmp("drop");
    const std::string a = tmp.file("a.txt", "aaa");
    const std::string b = tmp.file("b.txt", "bb");
    const std::string sub = tmp.dir("sub");
    const std::string deep = app::JoinPath(sub, "deep");
    std::string error;
    platform::CreateFolder(deep, error);

    // Clipboard round trip with the cut flag.
    std::vector<std::string> back;
    bool cut = true;
    CHECK(platform::SetClipboardFiles({ a, b }, false, error));
    CHECK(platform::ClipboardHasFiles());
    CHECK(platform::GetClipboardFiles(back, cut));
    CHECK_EQ(back.size(), (size_t)2);
    CHECK_EQ(back[0], a);
    CHECK(!cut);
    CHECK(platform::SetClipboardFiles({ b }, true, error));
    CHECK(platform::GetClipboardFiles(back, cut));
    CHECK_EQ(back.size(), (size_t)1);
    CHECK(cut);
    CHECK(platform::ClearClipboard());
    CHECK(!platform::ClipboardHasFiles());
    CHECK(!platform::GetClipboardFiles(back, cut));

    // Explorer's drop rule.
    CHECK(app::DefaultDropAction({ a }, sub, false, false) == app::DropAction::Move);
    CHECK(app::DefaultDropAction({ a }, sub, true, false) == app::DropAction::Copy);
    CHECK(app::DefaultDropAction({ a }, "Z:\\elsewhere", false, false) == app::DropAction::Copy);
    CHECK(app::DefaultDropAction({ a }, "Z:\\elsewhere", false, true) == app::DropAction::Move);

    CHECK(app::CanDropOn({ a }, sub));
    CHECK(!app::CanDropOn({ sub }, sub));
    CHECK(!app::CanDropOn({ sub }, deep));       // a folder into its own subtree
    CHECK(app::CanDropOn({ a }, tmp.path));      // same folder is allowed (copy makes " - Copy")
    CHECK(!app::CanDropOn({ a }, ""));

    app::AppState state;
    state.tabs.emplace_back();
    CHECK(app::NavigateTo(state.tabs[0], tmp.path, error));
    app::TickAppState(state);

    CHECK(app::DropPaths(state, { a }, sub, app::DropAction::Move, error));
    CHECK(platform::PathExists(app::JoinPath(sub, "a.txt")));
    CHECK(!platform::PathExists(a));
    CHECK(state.tabs[0].needsReload);

    CHECK(app::DropPaths(state, { b }, sub, app::DropAction::Copy, error));
    CHECK(platform::PathExists(app::JoinPath(sub, "b.txt")));
    CHECK(platform::PathExists(b));

    // Moving onto the folder the file is in is a quiet no-op.
    CHECK(app::DropPaths(state, { b }, tmp.path, app::DropAction::Move, error));
    CHECK(platform::PathExists(b));

    CHECK(!app::DropPaths(state, { sub }, deep, app::DropAction::Move, error));
    CHECK(!error.empty());
    CHECK(!app::DropPaths(state, { b }, "", app::DropAction::Copy, error));
}

// Every kind of entry undone against the real disk, and the refusals that
// keep undo from overwriting or throwing away what changed since. The
// Recycle Bin is the test's own (ctest points XDG_DATA_HOME at the build).
void TestUndo()
{
    TempDir tmp("undo");
    const std::string a = tmp.file("a.txt", "aaa");
    const std::string sub = tmp.dir("sub");
    app::AppState state;
    state.tabs.emplace_back();
    app::Tab& tab = state.active();
    std::string error;
    CHECK(app::NavigateTo(tab, tmp.path, error));
    app::ReloadIfNeeded(tab, state.settings);
    auto select = [&](const char* name) {
        app::ReloadIfNeeded(tab, state.settings);
        app::ClearSelection(tab);
        for (size_t i = 0; i < tab.entries.size(); ++i)
            if (tab.entries[i].name == name) tab.selected[i] = 1;
    };
    auto undoNewest = [&]() { return app::Undo(state, state.undoHistory.size() - 1, error); };

    // A new folder goes while empty, and stays once something is in it.
    CHECK(app::CreateFolderIn(state, tab, "fresh", error));
    CHECK_EQ(state.undoHistory.size(), (size_t)1);
    CHECK(state.undoHistory.back().kind == app::UndoKind::Create);
    CHECK(undoNewest());
    CHECK(!platform::PathExists(app::JoinPath(tmp.path, "fresh")));
    CHECK(state.undoHistory.empty());
    CHECK(app::CreateFolderIn(state, tab, "kept", error));
    tmp.file("kept/inside.txt");
    CHECK(!undoNewest());
    CHECK(!error.empty());
    CHECK(platform::PathExists(app::JoinPath(tmp.path, "kept/inside.txt")));
    CHECK(state.undoHistory.empty());   // tried once, then gone either way

    // Rename, and its question.
    app::ReloadIfNeeded(tab, state.settings);
    int idx = -1;
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == "a.txt") idx = (int)i;
    CHECK(app::RenameEntry(state, tab, idx, "b.txt", error));
    CHECK_EQ(state.undoHistory.back().label, "Rename 'a.txt' to 'b.txt'");
    CHECK_EQ(app::UndoQuestion(state, state.undoHistory.back()), "Rename 'b.txt' back to 'a.txt'?");
    CHECK(undoNewest());
    CHECK(platform::PathExists(a));
    CHECK(!platform::PathExists(app::JoinPath(tmp.path, "b.txt")));

    // A move goes back, unless something has taken its old place.
    CHECK(app::DropPaths(state, { a }, sub, app::DropAction::Move, error));
    CHECK_EQ(state.undoHistory.back().label, "Move 'a.txt' to sub");
    CHECK(undoNewest());
    CHECK(platform::PathExists(a));
    CHECK(!platform::PathExists(app::JoinPath(sub, "a.txt")));
    CHECK(app::DropPaths(state, { a }, sub, app::DropAction::Move, error));
    tmp.file("a.txt", "a newcomer");
    CHECK(!undoNewest());
    CHECK(platform::PathExists(app::JoinPath(sub, "a.txt")));
    // A move onto the folder it is in did nothing and records nothing.
    CHECK(app::DropPaths(state, { a }, tmp.path, app::DropAction::Move, error));
    CHECK(state.undoHistory.empty());

    // Copies go to the Recycle Bin, including the renamed " - Copy" one;
    // the originals stay.
    CHECK(app::DropPaths(state, { a }, tmp.path, app::DropAction::Copy, error));
    const std::string copy = app::JoinPath(tmp.path, "a - Copy.txt");
    CHECK(platform::PathExists(copy));
    CHECK_EQ(state.undoHistory.back().items.size(), (size_t)1);
    CHECK_EQ(state.undoHistory.back().items[0].to, copy);
    CHECK(undoNewest());
    CHECK(!platform::PathExists(copy));
    CHECK(platform::PathExists(a));

    // The Recycle Bin gives back what it took, contents and all; a
    // permanent delete leaves nothing to undo.
    select("a.txt");
    CHECK(app::DeleteSelected(state, tab, false, error));
    CHECK(!platform::PathExists(a));
    CHECK_EQ(state.undoHistory.back().label, "Delete 'a.txt'");
    CHECK(undoNewest());
    CHECK(platform::PathExists(a));
    {
        std::ifstream in(a);
        std::string content;
        std::getline(in, content);
        CHECK_EQ(content, "a newcomer");
    }
    CHECK(!app::Undo(state, 0, error));   // nothing left
    select("a.txt");
    CHECK(app::DeleteSelected(state, tab, true, error));
    CHECK(state.undoHistory.empty());

    // Out of order: the older of two entries can go first.
    const std::string c = tmp.file("c.txt");
    const std::string d = tmp.file("d.txt");
    CHECK(app::DropPaths(state, { c }, sub, app::DropAction::Move, error));
    CHECK(app::DropPaths(state, { d }, sub, app::DropAction::Move, error));
    CHECK(app::Undo(state, 0, error));
    CHECK(platform::PathExists(c));
    CHECK(!platform::PathExists(d));
    CHECK_EQ(state.undoHistory.size(), (size_t)1);
    CHECK_EQ(state.undoHistory[0].label, "Move 'd.txt' to sub");
    state.undoHistory.clear();

    // Only the last ten are kept.
    for (int i = 0; i < 12; ++i)
        CHECK(app::CreateFolderIn(state, tab, "n" + std::to_string(i), error));
    CHECK_EQ(state.undoHistory.size(), app::kUndoDepth);
    CHECK_EQ(state.undoHistory.front().label, "New folder 'n2'");
    CHECK_EQ(state.undoHistory.back().label, "New folder 'n11'");
}

void TestShortcuts()
{
    TempDir tmp("shortcuts");
    const std::string sub = tmp.dir("sub");
    tmp.file("a.txt");

    app::AppState state;
    app::InitAppState(state, tmp.path);
    app::Tab& tab = state.active();
    std::string error;
    CHECK(app::NavigateTo(tab, tmp.path, error));
    app::ReloadIfNeeded(tab, state.settings);

    // Nothing selected: the folder being shown. One folder selected: that
    // folder. A file selected: back to the folder being shown.
    CHECK_EQ(app::ShortcutCandidate(tab), tmp.path);
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == "sub") app::ClickSelect(tab, app::VisiblePosOf(tab, (int)i), false, false);
    CHECK_EQ(app::ShortcutCandidate(tab), sub);
    app::SelectAll(tab);
    CHECK_EQ(app::ShortcutCandidate(tab), tmp.path);

    CHECK(!app::ShortcutAssigned(state, 0));
    CHECK(!app::ShortcutAssigned(state, 99));
    app::AssignShortcut(state, 3, sub);
    CHECK(app::ShortcutAssigned(state, 3));
    CHECK_EQ(app::ShortcutPath(state, 3), sub);
    app::AssignShortcut(state, 99, sub);   // out of range is ignored
    app::AssignShortcut(state, 4, "");     // empty is ignored
    CHECK(!app::ShortcutAssigned(state, 4));

    // Assigning writes settings.ini right away; the slot survives a reload.
    app::Settings loaded;
    CHECK(app::LoadSettings(state.settingsFile, loaded));
    CHECK_EQ(loaded.shortcuts.size(), (size_t)app::kShortcutSlots);
    CHECK_EQ(loaded.shortcuts[3], sub);
    CHECK(loaded.shortcuts[0].empty());

    app::ClearShortcut(state, 3);
    CHECK(!app::ShortcutAssigned(state, 3));
    app::Settings reloaded;   // a load overlays the file onto defaults, so start fresh
    CHECK(app::LoadSettings(state.settingsFile, reloaded));
    CHECK(reloaded.shortcuts[3].empty());
}

// A real 2x2 RGBA PNG: red, green / blue, half-transparent white.
const unsigned char kTinyPng[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d,
    0x24, 0x00, 0x00, 0x00, 0x13, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0,
    0x1f, 0x0c, 0x81, 0x34, 0x08, 0x34, 0x00, 0x00, 0x49, 0x49, 0x09, 0x78, 0x28, 0xa0, 0xdb, 0x77,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };

void WriteBytes(const std::string& path, const unsigned char* bytes, size_t count)
{
    std::ofstream out(std::filesystem::path(reinterpret_cast<const char8_t*>(path.c_str())), std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes), (std::streamsize)count);
}

void TestImage()
{
    using namespace app;
    CHECK(IsViewableImage("png"));
    CHECK(IsViewableImage("jpg"));
    CHECK(IsViewableImage("gif"));
    CHECK(!IsViewableImage("webp"));   // stb_image has no webp; the shell gets it
    CHECK(!IsViewableImage("txt"));
    CHECK(!IsViewableImage(""));
    CHECK(IsVideo("mp4"));
    CHECK(IsVideo("mkv"));
    CHECK(!IsVideo("png"));
    CHECK(!IsVideo("ts"));             // TypeScript far more often than MPEG-TS
    CHECK(HasThumbnail("mov"));
    CHECK(HasThumbnail("jpg"));
    CHECK(!HasThumbnail("txt"));

    TempDir dir("image");
    const std::string png = JoinPath(dir.path, "tiny.png");
    WriteBytes(png, kTinyPng, sizeof(kTinyPng));

    DecodedImage img;
    std::string error;
    CHECK(DecodeImageFile(png, 0, img, error));
    CHECK_EQ(img.width, 2);
    CHECK_EQ(img.height, 2);
    CHECK_EQ(img.sourceWidth, 2);
    CHECK(img.hasAlpha);
    CHECK_EQ(img.rgba.size(), (size_t)16);
    CHECK_EQ((int)img.rgba[0], 255);    // top-left red
    CHECK_EQ((int)img.rgba[1], 0);
    CHECK_EQ((int)img.rgba[5], 255);    // top-right green
    CHECK_EQ((int)img.rgba[10], 255);   // bottom-left blue
    CHECK_EQ((int)img.rgba[15], 128);   // bottom-right alpha

    // Reduced to fit a 1-pixel limit: one box average of the four.
    DecodedImage small;
    CHECK(DecodeImageFile(png, 1, small, error));
    CHECK_EQ(small.width, 1);
    CHECK_EQ(small.height, 1);
    CHECK_EQ(small.sourceWidth, 2);
    CHECK_EQ(small.sourceHeight, 2);
    CHECK_EQ((int)small.rgba[0], 128);
    CHECK_EQ((int)small.rgba[1], 128);
    CHECK_EQ((int)small.rgba[2], 128);
    CHECK_EQ((int)small.rgba[3], 223);

    // Not an image at all.
    const std::string fake = JoinPath(dir.path, "fake.png");
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(fake.c_str()))) << "not really a png";
    DecodedImage bad;
    CHECK(!DecodeImageFile(fake, 0, bad, error));
    CHECK(!error.empty());
    CHECK(!DecodeImageFile(JoinPath(dir.path, "missing.png"), 0, bad, error));

    // Thumbnails: an image goes through the decoder; a "video" the
    // platform's thumbnailer cannot read fails cleanly.
    DecodedImage thumb;
    CHECK(DecodeThumbnail(png, 1, thumb, error));
    CHECK_EQ(thumb.width, 1);
    CHECK_EQ(thumb.sourceWidth, 2);
    const std::string fakeVideo = JoinPath(dir.path, "fake.mp4");
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(fakeVideo.c_str()))) << "not really a film";
    CHECK(!DecodeThumbnail(fakeVideo, 64, bad, error));
    CHECK(!error.empty());

    // Siblings: the folder's images in natural name order, nothing else.
    WriteBytes(JoinPath(dir.path, "img10.png"), kTinyPng, sizeof(kTinyPng));
    WriteBytes(JoinPath(dir.path, "img2.png"), kTinyPng, sizeof(kTinyPng));
    WriteBytes(JoinPath(dir.path, "a.jpg"), kTinyPng, sizeof(kTinyPng));
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(JoinPath(dir.path, "notes.txt").c_str()))) << "x";
    const std::vector<std::string> siblings = ImageSiblings(png);
    CHECK_EQ(siblings.size(), (size_t)5);
    if (siblings.size() == 5)
        {
        CHECK_EQ(PathName(siblings[0]), "a.jpg");
        CHECK_EQ(PathName(siblings[1]), "fake.png");
        CHECK_EQ(PathName(siblings[2]), "img2.png");
        CHECK_EQ(PathName(siblings[3]), "img10.png");
        CHECK_EQ(PathName(siblings[4]), "tiny.png");
        }

    // File views: one per path, ids never clash with folder views.
    AppState state;
    OpenTab(state, dir.path);
    const int first = OpenFileView(state, png);
    CHECK_EQ(first, 0);
    CHECK_EQ(OpenFileView(state, png), 0);
    CHECK_EQ(state.fileViews.size(), (size_t)1);
    CHECK(state.fileViews[0].id != state.tabs[0].id);
    OpenFileView(state, siblings[0]);
    CHECK_EQ(state.fileViews.size(), (size_t)2);
    CHECK_EQ(FindFileView(state, siblings[0]), 1);
    CloseFileView(state, 0);
    CHECK_EQ(state.fileViews.size(), (size_t)1);
    CHECK_EQ(FindFileView(state, png), -1);
    CHECK_EQ(FindFileView(state, siblings[0]), 0);

    // The preferences round-trip through settings; a thumbnail size the
    // menu does not offer is ignored.
    Settings s;
    CHECK(!s.openImagesInApp);   // double-click goes to the default program
    ApplySettingLine(s, "open_images_in_app", "1");
    CHECK(s.openImagesInApp);
    CHECK(SerializeSettings(s).find("open_images_in_app=1") != std::string::npos);
    ApplySettingLine(s, "open_images_in_app", "0");
    CHECK(!s.openImagesInApp);
    CHECK(SerializeSettings(s).find("open_images_in_app=0") != std::string::npos);
    CHECK(s.viewMode == ViewMode::Details);
    ApplySettingLine(s, "view_mode", "1");
    CHECK(s.viewMode == ViewMode::Thumbnails);
    ApplySettingLine(s, "thumbnail_size", "7");
    CHECK_EQ(s.thumbnailSize, 96);
    ApplySettingLine(s, "thumbnail_size", "128");
    CHECK_EQ(s.thumbnailSize, 128);
    CHECK(SerializeSettings(s).find("view_mode=1") != std::string::npos);
    CHECK(SerializeSettings(s).find("thumbnail_size=128") != std::string::npos);

    // A new tab starts in the remembered mode.
    AppState remembered;
    remembered.settings.viewMode = ViewMode::Thumbnails;
    OpenTab(remembered, dir.path);
    CHECK(remembered.active().viewMode == ViewMode::Thumbnails);
}

void TestGitRemotes()
{
    // Remote URLs to web pages.
    CHECK_EQ(app::RemoteWebUrl("git@github.com:SamirICS/davesplorer-sb.git"), "https://github.com/SamirICS/davesplorer-sb");
    CHECK_EQ(app::RemoteWebUrl("https://github.com/evaderkrub/davesplorer"), "https://github.com/evaderkrub/davesplorer");
    CHECK_EQ(app::RemoteWebUrl("https://github.com/a/b.git/"), "https://github.com/a/b");
    CHECK_EQ(app::RemoteWebUrl("https://user:s3cret@gitlab.example.com/g/sub/p.git"), "https://gitlab.example.com/g/sub/p");
    CHECK_EQ(app::RemoteWebUrl("http://intranet:8080/r.git"), "http://intranet:8080/r");
    CHECK_EQ(app::RemoteWebUrl("ssh://git@gitlab.example.com:2222/group/proj.git"), "https://gitlab.example.com/group/proj");
    CHECK_EQ(app::RemoteWebUrl("git://example.org/x/y.git"), "https://example.org/x/y");
    CHECK_EQ(app::RemoteWebUrl("bitbucket.org:team/repo"), "https://bitbucket.org/team/repo");
    CHECK_EQ(app::RemoteWebUrl("git@ssh.dev.azure.com:v3/org/proj/repo"), "https://dev.azure.com/org/proj/_git/repo");
    // Local paths and anything that is not a network remote have no page.
    CHECK_EQ(app::RemoteWebUrl("/srv/git/repo.git"), "");
    CHECK_EQ(app::RemoteWebUrl("../other"), "");
    CHECK_EQ(app::RemoteWebUrl("file:///srv/git/repo.git"), "");
    CHECK_EQ(app::RemoteWebUrl("C:/repos/x.git"), "");
    CHECK_EQ(app::RemoteWebUrl("C:\\repos\\x.git"), "");
    CHECK_EQ(app::RemoteWebUrl("dir/with:colon"), "");
    // Whatever a config file says, what comes out is an https page or
    // nothing -- never another scheme handed to the browser.
    CHECK_EQ(app::RemoteWebUrl("javascript:alert(1)"), "https://javascript/alert(1)");
    CHECK_EQ(app::RemoteWebUrl("ftp://host/x"), "");
    CHECK_EQ(app::RemoteWebUrl(""), "");
    CHECK_EQ(app::StripUrlCredentials("https://u:tok@host/p"), "https://host/p");
    CHECK_EQ(app::StripUrlCredentials("https://host/p@v2"), "https://host/p@v2");
    CHECK_EQ(app::StripUrlCredentials("git@host:p"), "git@host:p");
    // The opener refuses anything but a web page, before reaching the desktop.
    std::string openError;
    CHECK(!platform::OpenUrl("file:///etc/passwd", openError));
    CHECK(!openError.empty());
    CHECK(!platform::OpenUrl("javascript:alert(1)", openError));

    // A plain repository, found from a folder deep inside it. Quoting,
    // comments, the old [remote.x] spelling and a second url line.
    TempDir tmp("git");
    const std::string repo = tmp.dir("repo");
    std::string error;
    platform::CreateFolder(app::JoinPath(repo, ".git"), error);
    {
        std::ofstream cfg(app::JoinPath(app::JoinPath(repo, ".git"), "config"));
        cfg << "[core]\n\tbare = false\n"
            << "[remote \"origin\"]\n\turl = https://bob:tok@github.com/o/r.git  # inline\n\turl = https://mirror.example/r\n"
            << "\tfetch = +refs/heads/*:refs/remotes/origin/*\n"
            << "; a comment\n[Remote \"fork\"]\n\tURL = \"git@github.com:me/r.git\"\n"
            << "[remote.local]\n\turl = /srv/r.git\n"
            << "[branch \"main\"]\n\tremote = origin\n";
    }
    const std::string deep = app::JoinPath(app::JoinPath(repo, "src"), "ui");
    std::filesystem::create_directories(deep);
    std::string root;
    std::vector<app::GitRemote> r = app::FindGitRemotes(deep, &root);
    CHECK_EQ(root, repo);
    CHECK_EQ(r.size(), (size_t)3);
    CHECK_EQ(r[0].name, "origin");
    CHECK_EQ(r[0].url, "https://github.com/o/r.git");   // the token never leaves the file
    CHECK_EQ(r[0].webUrl, "https://github.com/o/r");
    CHECK_EQ(r[1].name, "fork");
    CHECK_EQ(r[1].webUrl, "https://github.com/me/r");
    CHECK_EQ(r[2].name, "local");
    CHECK_EQ(r[2].webUrl, "");
    CHECK_EQ(app::FindGitRemotes(repo).size(), (size_t)3);

    // A linked worktree: .git is a file naming the git directory, whose
    // commondir leads back to the main repository's config.
    const std::string wtGit = app::JoinPath(app::JoinPath(app::JoinPath(repo, ".git"), "worktrees"), "feature");
    std::filesystem::create_directories(wtGit);
    std::ofstream(app::JoinPath(wtGit, "commondir")) << "../..\n";
    const std::string wt = tmp.dir("feature");
    std::ofstream(app::JoinPath(wt, ".git")) << "gitdir: " << wtGit << "\n";
    r = app::FindGitRemotes(wt);
    CHECK_EQ(r.size(), (size_t)3);

    // A submodule: .git names its own git directory, relative, with its
    // own remotes.
    const std::string modGit = app::JoinPath(app::JoinPath(app::JoinPath(repo, ".git"), "modules"), "lib");
    std::filesystem::create_directories(modGit);
    std::ofstream(app::JoinPath(modGit, "config")) << "[remote \"origin\"]\n\turl = https://gitlab.example.com/x/lib.git\n";
    const std::string lib = app::JoinPath(repo, "lib");
    platform::CreateFolder(lib, error);
    std::ofstream(app::JoinPath(lib, ".git")) << "gitdir: ../.git/modules/lib\n";
    r = app::FindGitRemotes(lib, &root);
    CHECK_EQ(root, lib);
    CHECK_EQ(r.size(), (size_t)1);
    CHECK_EQ(r[0].webUrl, "https://gitlab.example.com/x/lib");

    // Outside any repository, and This PC: nothing.
    CHECK(app::FindGitRemotes(tmp.dir("plain")).empty());
    CHECK(app::FindGitRemotes("").empty());
    // A repository with no remotes.
    const std::string bare = tmp.dir("noremotes");
    platform::CreateFolder(app::JoinPath(bare, ".git"), error);
    std::ofstream(app::JoinPath(app::JoinPath(bare, ".git"), "config")) << "[core]\n";
    CHECK(app::FindGitRemotes(bare).empty());
}

void TestPinsAndLayouts()
{
    // Pinned views and recent layouts survive the settings round trip; a
    // pinned path may hold the separator itself.
    app::Settings s;
    s.pinnedViews.push_back(app::PinnedView{ 4, "/a|b", app::ViewMode::Thumbnails });
    s.pinnedViews.push_back(app::PinnedView{ 7, "", app::ViewMode::Details });
    app::AddRecentLayout(s, "/l/one.dslayout");
    app::AddRecentLayout(s, "/l/two.dslayout");
    app::AddRecentLayout(s, "/l/one.dslayout");   // again: back on top, not twice
    CHECK_EQ(s.recentLayouts.size(), (size_t)2);
    CHECK_EQ(s.recentLayouts[0], "/l/one.dslayout");
    for (int i = 0; i < 20; ++i) app::AddRecentLayout(s, "/l/" + std::to_string(i));
    CHECK_EQ(s.recentLayouts.size(), (size_t)app::kRecentLayouts);
    CHECK_EQ(s.recentLayouts[0], "/l/19");
    app::RemoveRecentLayout(s, "/l/19");
    CHECK_EQ(s.recentLayouts[0], "/l/18");

    app::Settings back;
    const std::string text = app::SerializeSettings(s);
    size_t pos = 0;
    while (pos < text.size())
        {
        const size_t nl = text.find('\n', pos);
        const std::string line = text.substr(pos, nl - pos);
        const size_t eq = line.find('=');
        if (eq != std::string::npos) app::ApplySettingLine(back, line.substr(0, eq), line.substr(eq + 1));
        pos = nl + 1;
        }
    CHECK_EQ(back.pinnedViews.size(), (size_t)2);
    CHECK_EQ(back.pinnedViews[0].id, 4);
    CHECK_EQ(back.pinnedViews[0].path, "/a|b");
    CHECK(back.pinnedViews[0].viewMode == app::ViewMode::Thumbnails);
    CHECK_EQ(back.pinnedViews[1].id, 7);
    CHECK_EQ(back.pinnedViews[1].path, "");
    CHECK(back.recentLayouts == s.recentLayouts);
    // A malformed or id-less pin is dropped, not half-read.
    app::ApplySettingLine(back, "pinned_view_9", "nonsense");
    app::ApplySettingLine(back, "pinned_view_9", "0|0|/x");
    CHECK_EQ(back.pinnedViews.size(), (size_t)2);

    // A layout round-trips: views with their pins, and the tree.
    app::Layout layout;
    layout.views = { { "/one", app::ViewMode::Details, true }, { "/two", app::ViewMode::Thumbnails, false }, { "", app::ViewMode::Details, false } };
    layout.active = 1;
    layout.root.split = app::LayoutSplit::LeftRight;
    layout.root.ratio = 0.25f;
    layout.root.children.resize(2);
    layout.root.children[0].nav = true;
    app::LayoutNode& right = layout.root.children[1];
    right.split = app::LayoutSplit::TopBottom;
    right.children.resize(2);
    right.children[0].views = { 0, 1 };
    right.children[0].selected = 1;
    right.children[1].views = { 2 };
    app::Layout parsed;
    std::string error;
    CHECK(app::ParseLayout(app::SerializeLayout(layout), parsed, error));
    CHECK_EQ(parsed.views.size(), (size_t)3);
    CHECK_EQ(parsed.views[0].path, "/one");
    CHECK(parsed.views[0].pinned && !parsed.views[1].pinned);
    CHECK(parsed.views[1].viewMode == app::ViewMode::Thumbnails);
    CHECK_EQ(parsed.views[2].path, "");
    CHECK_EQ(parsed.active, 1);
    CHECK(parsed.root.split == app::LayoutSplit::LeftRight);
    CHECK(parsed.root.ratio > 0.24f && parsed.root.ratio < 0.26f);
    CHECK(parsed.root.children[0].nav);
    CHECK(parsed.root.children[1].split == app::LayoutSplit::TopBottom);
    CHECK(parsed.root.children[1].children[0].views == std::vector<int>({ 0, 1 }));
    CHECK_EQ(parsed.root.children[1].children[0].selected, 1);
    CHECK(parsed.root.children[1].children[1].views == std::vector<int>({ 2 }));

    // Locks ride in the same field as pins; a file written before locks
    // reads as it did.
    layout.views[0].locked = true;
    layout.views[1].locked = true;
    CHECK(app::ParseLayout(app::SerializeLayout(layout), parsed, error));
    CHECK(parsed.views[0].pinned && parsed.views[0].locked);
    CHECK(!parsed.views[1].pinned && parsed.views[1].locked);
    CHECK(!parsed.views[2].pinned && !parsed.views[2].locked);
    CHECK(app::ParseLayout("version=1\nview=1|0|/a\nview=0|0|/b\n", parsed, error));
    CHECK(parsed.views[0].pinned && !parsed.views[0].locked && !parsed.views[1].locked);

    // Damaged files are refused with a reason, never half-applied.
    const std::string views = "version=1\nview=0|0|/a\nview=0|0|/b\n";
    CHECK(!app::ParseLayout("view=0|0|/a\ndock=(0)\n", parsed, error));               // no version
    CHECK(!app::ParseLayout("version=2\nview=0|0|/a\n", parsed, error));              // newer
    CHECK(!app::ParseLayout("version=1\n", parsed, error));                           // no views
    CHECK(!app::ParseLayout(views + "dock=(0 5)\n", parsed, error));                  // no such view
    CHECK(!app::ParseLayout(views + "dock=(x 0.5 (0) (0))\n", parsed, error));        // placed twice
    CHECK(!app::ParseLayout(views + "dock=(x 0.5 (0)\n", parsed, error));             // unbalanced
    CHECK(!app::ParseLayout(views + "dock=(x (0) (1))\n", parsed, error));            // no ratio
    CHECK(!app::ParseLayout(views + "dock=(nav nav)\n", parsed, error));
    CHECK(!error.empty());
    std::string deep = "dock=";
    for (int i = 0; i < 40; ++i) deep += "(x 0.5 ";
    CHECK(!app::ParseLayout(views + deep + "\n", parsed, error));
    // A tree that leaves a view out is fine: it is docked with the others.
    CHECK(app::ParseLayout(views + "dock=(x 9 (0) ())\nactive=99\n", parsed, error));
    CHECK(parsed.root.ratio < 0.951f);   // clamped to something usable
    CHECK_EQ(parsed.active, 1);

    TempDir tmp("pins");
    const std::string file = app::JoinPath(tmp.path, "work.dslayout");
    CHECK(app::SaveLayoutFile(file, layout, error));
    CHECK(app::LoadLayoutFile(file, parsed, error));
    CHECK_EQ(parsed.views.size(), (size_t)3);
    CHECK(!app::LoadLayoutFile(app::JoinPath(tmp.path, "missing.dslayout"), parsed, error));

    // Startup: pinned views reopen under the ids they had, the start folder
    // is not opened twice when a pin already shows it, and a pin whose
    // folder is gone is kept for next time rather than forgotten.
    const std::string a = tmp.dir("a");
    const std::string b = tmp.dir("b");
    {
        std::ofstream ini(app::JoinPath(tmp.path, "settings.ini"));
        ini << "start_path=" << b << "\n"
            << "pinned_view_0=5|1|" << a << "\n"
            << "pinned_view_1=3|0|" << b << "\n"
            << "pinned_view_2=9|0|" << app::JoinPath(tmp.path, "gone") << "\n"
            << "pinned_view_3=5|0|" << b << "\n";   // a duplicate id is ignored
    }
    app::AppState state;
    app::InitAppState(state, tmp.path);
    CHECK_EQ(state.tabs.size(), (size_t)2);
    CHECK_EQ(state.tabs[0].id, 5);
    CHECK_EQ(state.tabs[0].path, a);
    CHECK(state.tabs[0].pinned);
    CHECK(state.tabs[0].viewMode == app::ViewMode::Thumbnails);
    CHECK_EQ(state.tabs[1].id, 3);
    CHECK_EQ(state.activeTab, 1);                 // the start folder, already pinned
    CHECK_EQ(state.unavailablePins.size(), (size_t)1);
    const int fresh = app::OpenTab(state, a);
    CHECK(state.tabs[(size_t)fresh].id > 9);      // no new view takes a pinned id
    CHECK(!state.tabs[(size_t)fresh].pinned);

    // A command-line folder replaces only the unpinned views.
    CHECK(app::ApplyStartArgument(state, tmp.path));
    CHECK_EQ(state.tabs.size(), (size_t)3);
    CHECK_EQ(state.active().path, tmp.path);
    CHECK(state.tabs[0].pinned && state.tabs[1].pinned);

    // Unpinning is written at once; the missing folder's pin stays.
    app::SetPinned(state, 0, false);
    app::SetPinned(state, 2, true);
    app::Settings onDisk;
    CHECK(app::LoadSettings(state.settingsFile, onDisk));
    CHECK_EQ(onDisk.pinnedViews.size(), (size_t)3);
    CHECK_EQ(onDisk.pinnedViews[0].id, 3);
    CHECK_EQ(onDisk.pinnedViews[1].path, tmp.path);
    CHECK_EQ(onDisk.pinnedViews[2].id, 9);

    // With no pin on it, the start folder gets a view of its own, after
    // the pinned ones.
    state.activeTab = 0;   // a, unpinned above
    app::SaveAppState(state);
    app::AppState again;
    app::InitAppState(again, tmp.path);
    CHECK_EQ(again.tabs.size(), (size_t)3);
    CHECK(again.tabs[0].pinned && again.tabs[1].pinned);
    CHECK_EQ(again.tabs[1].path, tmp.path);
    CHECK_EQ(again.tabs[2].path, a);
    CHECK(!again.tabs[2].pinned);
    CHECK_EQ(again.activeTab, 2);
    CHECK_EQ(again.layoutsDir, app::JoinPath(tmp.path, "layouts"));
}

void TestAppState()
{
    TempDir tmp("state");
    app::AppState state;
    app::InitAppState(state, tmp.path);
    CHECK_EQ(state.tabs.size(), (size_t)1);
    CHECK(!state.drives.empty());
    CHECK(!state.quickAccess.empty());
    CHECK_EQ(state.settingsFile, app::JoinPath(tmp.path, "settings.ini"));

    // A change is written within moments, once, and atomically: a run that
    // ends without a clean exit keeps it.
    {
    state.settingsCheckAt = {};
    app::SaveAppStateIfChanged(state);   // whatever start-up settled on
    state.settingsCheckAt = {};
    CHECK(!app::SaveAppStateIfChanged(state));   // nothing new
    state.settings.fontSize = 24.0f;
    state.settings.fontFamily = "Ubuntu";
    CHECK(!app::SaveAppStateIfChanged(state));   // too soon after the last look
    state.settingsCheckAt = {};
    CHECK(app::SaveAppStateIfChanged(state));
    CHECK(!platform::PathExists(state.settingsFile + ".tmp"));
    app::Settings reread;
    CHECK(app::LoadSettings(state.settingsFile, reread));
    CHECK_EQ(reread.fontSize, 24.0f);
    CHECK_EQ(reread.fontFamily, std::string("Ubuntu"));
    state.settingsCheckAt = {};
    CHECK(!app::SaveAppStateIfChanged(state));
    }

    const int second = app::OpenTab(state, "");
    CHECK_EQ(second, 1);
    CHECK_EQ(state.activeTab, 1);
    CHECK(state.tabs[0].id != state.tabs[1].id);
    app::CloseTab(state, 0);
    CHECK_EQ(state.tabs.size(), (size_t)1);
    CHECK_EQ(state.activeTab, 0);
    CHECK(!state.quitRequested);
    app::CloseTab(state, 0);
    CHECK(state.quitRequested);   // last tab closing means exit, like Explorer

    state.settings.startPath = "";
    app::SaveAppState(state);
    CHECK(platform::PathExists(state.settingsFile));
    app::Settings loaded;
    CHECK(app::LoadSettings(state.settingsFile, loaded));
    CHECK_EQ(loaded.startPath, state.active().path);

    CHECK_EQ(app::LocationTitle(state, ""), "This PC");
    CHECK_EQ(app::LocationTitle(state, state.drives[0].root), state.drives[0].displayName);

    // Command-line argument: a folder opens there, a file opens its folder
    // with the file selected, and a quoted path is unwrapped. Anything
    // that is not a path lands on This PC.
    const std::string sub = tmp.dir("arg");
    const std::string file = tmp.file("arg.txt", "x");
    CHECK(app::ApplyStartArgument(state, sub));
    CHECK_EQ(state.tabs.size(), (size_t)1);
    CHECK_EQ(state.active().path, sub);
    CHECK(app::ApplyStartArgument(state, "\"" + sub + "/\""));
    CHECK_EQ(state.active().path, sub);
    CHECK(app::ApplyStartArgument(state, file));
    CHECK_EQ(state.active().path, tmp.path);
    app::TickAppState(state);
    CHECK_EQ(app::SelectedCount(state.active()), 1);
    CHECK_EQ(app::SelectedPaths(state.active())[0], file);
    CHECK_EQ(state.active().entries[(size_t)state.active().focused].name, "arg.txt");
    // Explorer's own switches are accepted, so davesplorer.exe can be run
    // with the arguments a program would give explorer.exe.
    CHECK(app::ApplyStartArgument(state, "/select,\"" + file + "\""));
    CHECK_EQ(state.active().path, tmp.path);
    CHECK_EQ(state.active().selectOnLoad, "arg.txt");
    CHECK(app::ApplyStartArgument(state, "/SELECT," + sub));   // a folder: shown selected in its parent
    CHECK_EQ(state.active().path, tmp.path);
    CHECK_EQ(state.active().selectOnLoad, "arg");
    CHECK(app::ApplyStartArgument(state, "/e," + sub));
    CHECK_EQ(state.active().path, sub);
    CHECK(!app::ApplyStartArgument(state, "::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"));
    CHECK_EQ(state.active().path, "");
    CHECK(!app::ApplyStartArgument(state, app::JoinPath(tmp.path, "missing")));
    CHECK_EQ(state.active().path, "");
}

// Subfolders opened in place: the walk runs on a worker thread, so the
// tab is ticked until it settles, exactly as a frame would.
void PumpUntilQuiet(app::AppState& state)
{
    for (int i = 0; i < 4000; ++i)
        {
        app::TickAppState(state);
        bool busy = false;
        for (const app::Tab& t : state.tabs) busy = busy || t.scanning;
        if (!busy) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    CHECK(false);   // the walk never finished
}

#ifdef __linux__
// Folder sizes come from a worker. Each pass is a frame: a tick, then the
// on-screen views asking, as FilesPane does, until nothing is queued.
void PumpSizes(app::AppState& state)
{
    for (int i = 0; i < 4000; ++i)
        {
        app::TickAppState(state);
        bool busy = false;
        for (app::Tab& t : state.tabs)
            {
            app::UpdateFolderSizes(t, state.settings, true);
            busy = busy || t.sizing || app::foldersize::Busy(t.id);
            }
        if (!busy) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    CHECK(false);   // the walk never finished
}

void WriteBytes(const std::string& path, size_t n)
{
    std::ofstream(path) << std::string(n, 'x');
}

int RowNamed(const app::Tab& tab, const char* name)
{
    for (size_t i = 0; i < tab.entries.size(); ++i)
        if (tab.entries[i].name == name) return (int)i;
    return -1;
}

app::foldersize::State SizeStateOf(const app::Tab& tab, const char* name)
{
    const int i = RowNamed(tab, name);
    if (i < 0 || (size_t)i >= tab.sizeState.size()) return app::foldersize::State::None;
    return (app::foldersize::State)(tab.sizeState[(size_t)i] & ~app::foldersize::kPartialBit);
}

uint64_t SizeOf(const app::Tab& tab, const char* name)
{
    const int i = RowNamed(tab, name);
    return i < 0 ? ~0ull : tab.entries[(size_t)i].size;
}

void TestFolderSizes()
{
    using platform::MountKind;
    CHECK(platform::ClassifyFsType("ext4") == MountKind::Local);
    CHECK(platform::ClassifyFsType("exfat") == MountKind::Local);
    CHECK(platform::ClassifyFsType("fuseblk") == MountKind::Local);   // ntfs-3g on a USB disk
    CHECK(platform::ClassifyFsType("btrfs") == MountKind::Local);
    CHECK(platform::ClassifyFsType("tmpfs") == MountKind::Local);
    CHECK(platform::ClassifyFsType("nfs4") == MountKind::Network);
    CHECK(platform::ClassifyFsType("cifs") == MountKind::Network);
    CHECK(platform::ClassifyFsType("fuse.sshfs") == MountKind::Network);
    CHECK(platform::ClassifyFsType("fuse.gvfsd-fuse") == MountKind::Network);
    CHECK(platform::ClassifyFsType("proc") == MountKind::Pseudo);
    CHECK(platform::ClassifyFsType("sysfs") == MountKind::Pseudo);
    CHECK(platform::ClassifyMount("/proc") == MountKind::Pseudo);

    app::foldersize::Shutdown();   // nothing remembered from before
    TempDir tmp("sizes");
    const std::string a = tmp.dir("a");
    const std::string inner = app::JoinPath(a, "inner");
    const std::string deep = app::JoinPath(inner, "deep");
    std::string error;
    platform::CreateFolder(inner, error);
    platform::CreateFolder(deep, error);
    WriteBytes(app::JoinPath(a, "one"), 100);
    WriteBytes(app::JoinPath(inner, "two"), 200);
    WriteBytes(app::JoinPath(deep, "three"), 300);
    // b: a file and a hard link to it, counted once; a link back up to the
    // root and a link to a file, neither followed.
    const std::string b = tmp.dir("b");
    WriteBytes(app::JoinPath(b, "x"), 50);
    CHECK(link(app::JoinPath(b, "x").c_str(), app::JoinPath(b, "hard").c_str()) == 0);
    CHECK(symlink(tmp.path.c_str(), app::JoinPath(b, "loop").c_str()) == 0);
    CHECK(symlink(app::JoinPath(a, "one").c_str(), app::JoinPath(b, "linkfile").c_str()) == 0);
    tmp.dir("empty");
    WriteBytes(app::JoinPath(tmp.path, "top.txt"), 7);

    app::AppState state;
    app::InitAppState(state, tmp.path);
    state.tabs.clear();
    app::OpenTab(state, tmp.path);
    app::Tab& tab = state.active();
    app::TickAppState(state);

    // Off: nothing is asked for and the rows stay unmeasured.
    state.settings.showFolderSizes = false;
    app::UpdateFolderSizes(tab, state.settings, true);
    CHECK(!tab.sizing);
    CHECK(!app::foldersize::Busy(tab.id));
    CHECK(SizeStateOf(tab, "a") == app::foldersize::State::None);
    CHECK_EQ(SizeOf(tab, "a"), 0ull);

    // On: every folder shown is measured.
    state.settings.showFolderSizes = true;
    app::FolderSizesToggled(state);
    PumpSizes(state);
    CHECK(SizeStateOf(tab, "a") == app::foldersize::State::Done);
    CHECK_EQ(SizeOf(tab, "a"), 600ull);
    CHECK_EQ(SizeOf(tab, "b"), 50ull);
    CHECK(SizeStateOf(tab, "empty") == app::foldersize::State::Done);
    CHECK_EQ(SizeOf(tab, "empty"), 0ull);
    app::foldersize::Totals totals;
    CHECK(app::foldersize::Query(a, tab.entries[(size_t)RowNamed(tab, "a")].modified, totals) == app::foldersize::State::Done);
    CHECK_EQ(totals.files, 3ull);
    CHECK_EQ(totals.folders, 2ull);
    CHECK(!totals.partial);

    // A measured folder counts toward the selection's total.
    app::ClearSelection(tab);
    tab.selected[(size_t)RowNamed(tab, "a")] = 1;
    tab.selected[(size_t)RowNamed(tab, "top.txt")] = 1;
    CHECK_EQ(app::SelectedBytes(tab), 607ull);

    // Going down into a measured folder reads nothing: the walk of `a`
    // kept the totals of the folders inside it.
    const uint64_t reads = app::foldersize::FoldersRead();
    CHECK(app::NavigateTo(tab, a, error));
    PumpSizes(state);
    CHECK_EQ(SizeOf(tab, "inner"), 500ull);
    CHECK(SizeStateOf(tab, "inner") == app::foldersize::State::Done);
    CHECK_EQ(app::foldersize::FoldersRead(), reads);

    // A change made outside the program shows after F5.
    WriteBytes(app::JoinPath(deep, "four"), 1000);
    app::Rescan(tab);
    PumpSizes(state);
    CHECK_EQ(SizeOf(tab, "inner"), 1500ull);
    // Rescan forgot the folders above too, so `a` is measured again.
    CHECK(app::NavigateTo(tab, tmp.path, error));
    PumpSizes(state);
    CHECK_EQ(SizeOf(tab, "a"), 1600ull);

    // A delete through the program forgets what counted the file.
    CHECK(app::NavigateTo(tab, a, error));
    PumpSizes(state);
    app::ClearSelection(tab);
    tab.selected[(size_t)RowNamed(tab, "one")] = 1;
    CHECK(app::DeleteSelected(state, tab, true, error));
    CHECK(app::NavigateTo(tab, tmp.path, error));
    PumpSizes(state);
    CHECK_EQ(SizeOf(tab, "a"), 1500ull);

    // A walk the view no longer wants is dropped.
    state.settings.showFolderSizes = false;
    app::FolderSizesToggled(state);
    app::foldersize::Invalidate(b);
    app::foldersize::Request(tab.id, b, tab.entries[(size_t)RowNamed(tab, "b")].modified, false);
    app::foldersize::Cancel(tab.id);
    CHECK(!app::foldersize::Busy(tab.id));

    // Calculate size measures the selection with the toggle off.
    app::TickAppState(state);
    app::UpdateFolderSizes(tab, state.settings, true);
    CHECK(SizeStateOf(tab, "b") == app::foldersize::State::None);
    app::ClearSelection(tab);
    tab.selected[(size_t)RowNamed(tab, "b")] = 1;
    app::CalculateSelectedSizes(tab);
    PumpSizes(state);
    CHECK(SizeStateOf(tab, "b") == app::foldersize::State::Done);
    CHECK_EQ(SizeOf(tab, "b"), 50ull);
    app::foldersize::Shutdown();
}
#endif

void TestExpandedTree()
{
    TempDir tmp("tree");
    tmp.file("alpha.txt", "aaa");
    const std::string sub = tmp.dir("sub");
    std::string error;
    platform::CreateFolder(app::JoinPath(sub, "deeper"), error);
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(app::JoinPath(sub, "inner.txt").c_str()))) << "i";
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(
        app::JoinPath(app::JoinPath(sub, "deeper"), "leaf.txt").c_str()))) << "l";

    app::AppState state;
    app::InitAppState(state, tmp.path);
    state.tabs.clear();
    app::OpenTab(state, tmp.path);
    app::Tab& tab = state.active();
    app::TickAppState(state);
    CHECK_EQ(tab.entries.size(), (size_t)2);
    CHECK(!tab.expandAll);

    app::SetExpandAll(tab, state.settings, true);
    PumpUntilQuiet(state);
    CHECK(tab.expandAll);
    CHECK(!tab.scanTruncated);
    CHECK_EQ(tab.entries.size(), (size_t)5);   // alpha.txt, sub, inner.txt, deeper, leaf.txt
    CHECK_EQ(tab.visible.size(), (size_t)5);

    auto pos = [&](const char* name) {
        for (size_t p = 0; p < tab.visible.size(); ++p)
            if (tab.entries[(size_t)tab.visible[p]].name == name) return (int)p;
        return -1;
    };
    auto entry = [&](const char* name) {
        const int p = pos(name);
        return p < 0 ? -1 : tab.visible[(size_t)p];
    };
    // Depth first, siblings sorted among themselves: everything under sub
    // comes before the root's own file, and leaf.txt sits under deeper.
    CHECK_EQ(pos("sub"), 0);
    CHECK_EQ(pos("deeper"), 1);
    CHECK_EQ(pos("leaf.txt"), 2);
    CHECK_EQ(pos("inner.txt"), 3);
    CHECK_EQ(pos("alpha.txt"), 4);
    CHECK_EQ(tab.nodes[(size_t)entry("deeper")].depth, 1);
    CHECK_EQ(tab.nodes[(size_t)entry("leaf.txt")].depth, 2);
    CHECK_EQ(tab.nodes[(size_t)entry("leaf.txt")].parent, entry("deeper"));

    // A search reaches into the tree and keeps the folders that lead to a
    // match, so the answer can be seen where it lives.
    tab.filter = "leaf";
    app::ApplyView(tab, state.settings);
    CHECK_EQ(tab.visible.size(), (size_t)3);
    CHECK_EQ(tab.entries[(size_t)tab.visible[0]].name, "sub");
    CHECK_EQ(tab.entries[(size_t)tab.visible[2]].name, "leaf.txt");
    tab.filter.clear();
    app::ApplyView(tab, state.settings);

    // Closing one folder takes its whole subtree out of view and drops the
    // selection inside it; re-opening is instant, nothing is re-read.
    const int subIndex = entry("sub");
    tab.selected[(size_t)entry("leaf.txt")] = 1;
    tab.focused = entry("leaf.txt");
    app::CollapseEntry(tab, state.settings, subIndex);
    CHECK_EQ(tab.visible.size(), (size_t)2);
    CHECK_EQ(app::SelectedCount(tab), 0);
    CHECK_EQ(tab.focused, subIndex);
    CHECK_EQ(tab.entries.size(), (size_t)5);   // kept, just not shown
    app::ExpandEntry(tab, state.settings, subIndex);
    CHECK_EQ(tab.visible.size(), (size_t)5);
    CHECK_EQ(tab.entries.size(), (size_t)5);

    // A name that only exists in a subfolder says nothing about what this
    // folder can hold.
    CHECK_EQ(app::UniqueNewName(tab, "leaf.txt"), "leaf.txt");
    CHECK_EQ(app::UniqueNewName(tab, "alpha.txt"), "alpha (2).txt");

    // Off again: exactly the folder's own listing.
    app::SetExpandAll(tab, state.settings, false);
    CHECK(!tab.expandAll);
    CHECK_EQ(tab.entries.size(), (size_t)2);
    CHECK_EQ(tab.visible.size(), (size_t)2);
    CHECK_EQ(tab.nodes.size(), (size_t)2);

    // Expansion belongs to the folder it was asked for: navigating away
    // never starts a walk of wherever the user landed.
    app::SetExpandAll(tab, state.settings, true);
    PumpUntilQuiet(state);
    CHECK_EQ(tab.entries.size(), (size_t)5);
    CHECK(app::NavigateTo(tab, sub, error));
    app::TickAppState(state);
    CHECK(!tab.expandAll);
    CHECK_EQ(tab.entries.size(), (size_t)2);   // inner.txt and deeper, nothing below
}


void TestTextFile()
{
    using namespace app;
    namespace text = app::text;
    CHECK(text::IsTextExtension("py"));
    CHECK(text::IsTextExtension("sh"));
    CHECK(text::IsTextExtension("json"));
    CHECK(!text::IsTextExtension("md"));    // Markdown has its own viewer
    CHECK(!text::IsTextExtension("png"));
    FileViewKind kind{};
    CHECK(ViewableInApp("py", kind) && kind == FileViewKind::Text);
    CHECK(ViewableInApp("md", kind) && kind == FileViewKind::Markdown);
    CHECK(!OpensInApp(Settings{}, "json"));   // the default program, unless asked
    Settings on;
    on.openTextInApp = true;
    CHECK(OpensInApp(on, "json"));
    CHECK(!OpensInApp(on, "md"));   // documents follow their own preference

    // What reads as text.
    CHECK(text::LooksLikeText(""));
    CHECK(text::LooksLikeText("#!/bin/sh\necho hi\r\n\tdone\n"));
    CHECK(text::LooksLikeText("caf\xC3\xA9 na\xC3\xAFve"));
    CHECK(text::LooksLikeText("ends mid-character \xE2\x82"));        // the 8 KB cut can land there
    CHECK(text::LooksLikeText("Latin-1: caf\xE9 et na\xEFve, mostly ASCII"));
    CHECK(text::LooksLikeText("\x1b[31mred\x1b[0m log line\n"));       // colour codes in a log
    CHECK(text::LooksLikeText(std::string("\xFF\xFEh\0i\0", 6)));    // UTF-16 with its mark
    CHECK(!text::LooksLikeText(std::string("ELF\0\x02\x01", 6)));
    CHECK(!text::LooksLikeText("\x01\x02\x03\x04\x05\x06\x07\x08 binary"));

    // Lines, whatever the file ends them with.
    text::Document doc = text::Decode("one\ntwo\nthree\n");
    CHECK_EQ(doc.LineCount(), (size_t)3);
    CHECK_EQ(std::string(doc.Line(2)), "three");
    CHECK(doc.lineEnding == text::LineEnding::LF);
    CHECK(doc.encoding == text::Encoding::Utf8);
    CHECK_EQ(doc.LineOf(4), (size_t)1);
    CHECK_EQ(doc.LineOf(0), (size_t)0);
    doc = text::Decode("a\r\nb\r\n\r\nc");
    CHECK_EQ(doc.LineCount(), (size_t)4);
    CHECK_EQ(std::string(doc.Line(2)), "");
    CHECK_EQ(std::string(doc.Line(3)), "c");
    CHECK(doc.lineEnding == text::LineEnding::CRLF);
    CHECK(text::Decode("a\rb\nc").lineEnding == text::LineEnding::Mixed);
    CHECK(text::Decode("old mac\rfile").lineEnding == text::LineEnding::CR);
    doc = text::Decode("");
    CHECK_EQ(doc.LineCount(), (size_t)1);
    CHECK(doc.lineEnding == text::LineEnding::None);
    // Tabs run to the next stop; the longest line counts columns.
    CHECK_EQ(text::Decode("ab\tc\nx").longestLine, (size_t)5);

    // Encodings: a BOM is dropped, UTF-16 becomes UTF-8, bytes that are
    // not UTF-8 are Latin-1, and control characters are made visible.
    doc = text::Decode("\xEF\xBB\xBFhi");
    CHECK(doc.encoding == text::Encoding::Utf8Bom);
    CHECK_EQ(doc.text, "hi");
    doc = text::Decode(std::string("\xFF\xFEh\0\xE9\0\n\0\x3D\xD8\x00\xDE", 12));
    CHECK(doc.encoding == text::Encoding::Utf16LE);
    CHECK_EQ(doc.text, "h\xC3\xA9\n\xF0\x9F\x98\x80");
    doc = text::Decode(std::string("\xFE\xFF\0o\0k", 6));
    CHECK(doc.encoding == text::Encoding::Utf16BE);
    CHECK_EQ(doc.text, "ok");
    doc = text::Decode("caf\xE9");
    CHECK(doc.encoding == text::Encoding::Latin1);
    CHECK_EQ(doc.text, "caf\xC3\xA9");
    CHECK_EQ(text::Decode(std::string("a\0b\x01", 4)).text, "a\xEF\xBF\xBD" "b\xEF\xBF\xBD");
    CHECK_EQ(text::Decode("tab\tkept").text, "tab\tkept");
    std::string cut = "ab\xE2\x82";            // a euro sign, cut short
    text::TrimToCharacter(cut);
    CHECK_EQ(cut, "ab");
    cut = "ab\xE2\x82\xAC";                    // and whole
    text::TrimToCharacter(cut);
    CHECK_EQ(cut, "ab\xE2\x82\xAC");
    cut = "plain";
    text::TrimToCharacter(cut);
    CHECK_EQ(cut, "plain");

    // Find ignores ASCII case and does not overlap.
    const std::vector<size_t> hits = text::FindAll("Fox fox FOX foxfox", "fox", 100);
    CHECK_EQ(hits.size(), (size_t)5);
    if (hits.size() == 5) CHECK_EQ(hits[4], (size_t)15);
    CHECK_EQ(text::FindAll("aaaa", "aa", 100).size(), (size_t)2);
    CHECK_EQ(text::FindAll("fox fox fox", "fox", 2).size(), (size_t)2);
    CHECK(text::FindAll("anything", "", 100).empty());

    // Files: a known extension is enough; without one, the content decides.
    TempDir dir("text");
    const std::string script = JoinPath(dir.path, "build");
    const std::string blob = JoinPath(dir.path, "blob");
    const std::string page = JoinPath(dir.path, "page.html");
    WriteBytes(script, reinterpret_cast<const unsigned char*>("#!/bin/sh\nmake\n"), 15);
    const unsigned char binary[] = { 0x7f, 'E', 'L', 'F', 0, 0, 1, 2 };
    WriteBytes(blob, binary, sizeof binary);
    WriteBytes(page, reinterpret_cast<const unsigned char*>("<html></html>"), 13);
    CHECK(text::FileLooksLikeText(script));
    CHECK(!text::FileLooksLikeText(blob));
    CHECK(!text::FileLooksLikeText(dir.path));   // a folder is never read
    CHECK(ViewableFileInApp(script, "", kind) && kind == FileViewKind::Text);
    CHECK(!ViewableFileInApp(blob, "", kind));
    CHECK(ViewableFileInApp(page, "html", kind) && kind == FileViewKind::Text);   // View in Davesplorer offers it

    platform::FileEntry entry;
    entry.path = script;
    CHECK(OpensInApp(on, entry));
    CHECK(!OpensInApp(Settings{}, entry));
    entry.isExecutable = true;                    // a program is run, not read
    CHECK(!OpensInApp(on, entry));
    entry.isExecutable = false;
    entry.path = blob;
    CHECK(!OpensInApp(on, entry));
    entry.path = page;
    entry.extension = "html";                     // the browser keeps its pages
    CHECK(!OpensInApp(on, entry));

    AppState state;
    OpenTab(state, dir.path);
    CHECK(state.fileViews.at((size_t)OpenFileView(state, script)).kind == FileViewKind::Text);

    // The preference survives a save and a load.
    Settings saved;
    saved.openTextInApp = false;
    const std::string file = JoinPath(dir.path, "settings.ini");
    std::string error;
    CHECK(SaveSettings(file, saved, error));
    Settings loaded;
    LoadSettings(file, loaded);
    CHECK(!loaded.openTextInApp);
}

void TestMarkdown()
{
    namespace md = app::md;
    CHECK(md::IsMarkdown("md"));
    CHECK(md::IsMarkdown("markdown"));
    CHECK(!md::IsMarkdown("txt"));
    CHECK(!app::OpensInApp(app::Settings{}, "md"));    // the default program, unless asked
    CHECK(!app::OpensInApp(app::Settings{}, "pdf"));
    app::Settings on;
    on.openDocumentsInApp = true;
    CHECK(app::OpensInApp(on, "md"));
    CHECK(app::OpensInApp(on, "pdf"));
    CHECK(!app::OpensInApp(on, "png"));   // images follow their own preference

    // Blocks, in order, with their nesting.
    const md::Document doc = md::Parse(
        "# Title\n"
        "\n"
        "Some *em* and **strong** and `code` and [a link](docs/a%20b.md#part).\n"
        "\n"
        "- one\n"
        "- two\n"
        "  - nested\n"
        "- [x] done\n"
        "\n"
        "1. first\n"
        "2. second\n"
        "\n"
        "> quoted\n"
        "\n"
        "```cpp\n"
        "int x;\n"
        "```\n"
        "\n"
        "| A | B |\n"
        "|:--|--:|\n"
        "| 1 | 2 |\n"
        "\n"
        "---\n"
        "\n"
        "## Title\n");
    std::vector<md::BlockKind> kinds;
    for (const md::Block& b : doc.blocks) kinds.push_back(b.kind);
    const std::vector<md::BlockKind> want = {
        md::BlockKind::Heading, md::BlockKind::Paragraph,
        md::BlockKind::Paragraph, md::BlockKind::Paragraph, md::BlockKind::Paragraph, md::BlockKind::Paragraph,
        md::BlockKind::Paragraph, md::BlockKind::Paragraph,
        md::BlockKind::Paragraph,
        md::BlockKind::Code, md::BlockKind::Table, md::BlockKind::Rule, md::BlockKind::Heading,
    };
    CHECK(kinds == want);
    if (kinds == want)
        {
        CHECK_EQ(doc.blocks[0].level, 1);
        CHECK_EQ(doc.blocks[0].anchor, std::string("title"));
        CHECK_EQ(doc.blocks[12].anchor, std::string("title-1"));   // duplicates are numbered
        const md::Block& p = doc.blocks[1];
        CHECK_EQ(md::PlainText(p.spans), std::string("Some em and strong and code and a link."));
        bool sawEm = false, sawBold = false, sawCode = false, sawLink = false;
        for (const md::Span& s : p.spans)
            {
            if (s.text == "em") sawEm = (s.style & md::kItalic) != 0;
            if (s.text == "strong") sawBold = (s.style & md::kBold) != 0;
            if (s.text == "code") sawCode = (s.style & md::kCode) != 0;
            if (s.text == "a link") sawLink = s.link >= 0 && doc.links[(size_t)s.link] == "docs/a%20b.md#part";
            }
        CHECK(sawEm);
        CHECK(sawBold);
        CHECK(sawCode);
        CHECK(sawLink);
        // Bullets carry no marker text; the nested one is a level deeper.
        CHECK(doc.blocks[2].itemStart);
        CHECK(doc.blocks[2].marker.empty());
        CHECK_EQ(doc.blocks[2].listDepth, 1);
        CHECK(doc.blocks[2].tight);
        CHECK_EQ(doc.blocks[4].listDepth, 2);
        CHECK_EQ(md::PlainText(doc.blocks[4].spans), std::string("nested"));
        CHECK_EQ(doc.blocks[5].task, 2);
        CHECK_EQ(md::PlainText(doc.blocks[5].spans), std::string("done"));
        CHECK_EQ(doc.blocks[6].marker, std::string("1."));
        CHECK_EQ(doc.blocks[7].marker, std::string("2."));
        CHECK_EQ(doc.blocks[8].quoteDepth, 1);
        CHECK_EQ(doc.blocks[9].code, std::string("int x;"));
        CHECK_EQ(doc.blocks[9].language, std::string("cpp"));
        const md::Block& t = doc.blocks[10];
        CHECK_EQ(t.rows.size(), (size_t)2);
        CHECK_EQ(t.headerRows, 1);
        CHECK(t.align.size() == 2 && t.align[0] == md::Align::Left && t.align[1] == md::Align::Right);
        CHECK_EQ(md::PlainText(t.rows[1][1]), std::string("2"));
        }

    // Pictures, entities, breaks, raw HTML and front matter.
    const md::Document html = md::Parse(
        "---\n"
        "title: x\n"
        "---\n"
        "<p align=\"center\"><img src=\"logo.png\" alt=\"Logo\"></p>\n"
        "\n"
        "A&amp;B line<br>next ![shot](img/s.png) <!-- gone -->\n");
    CHECK(!html.blocks.empty() && html.blocks[0].kind == md::BlockKind::Code && html.blocks[0].code == "title: x");
    CHECK_EQ(html.images.size(), (size_t)2);
    if (html.images.size() == 2)
        {
        CHECK_EQ(html.images[0], std::string("logo.png"));
        CHECK_EQ(html.images[1], std::string("img/s.png"));
        }
    bool centered = false, sawBreak = false, sawAmp = false;
    for (const md::Block& b : html.blocks)
        {
        if (b.centered && !b.spans.empty() && b.spans[0].kind == md::SpanKind::Image && b.spans[0].text == "Logo") centered = true;
        for (const md::Span& s : b.spans)
            {
            if (s.kind == md::SpanKind::HardBreak) sawBreak = true;
            if (s.text.find("A&B") != std::string::npos) sawAmp = true;
            }
        }
    CHECK(centered);
    CHECK(sawBreak);
    CHECK(sawAmp);

    CHECK_EQ(md::Slug("Getting Started: Linux & macOS"), std::string("getting-started-linux--macos"));

    // Where links go.
#ifdef _WIN32
    const std::string doc1 = "C:\\proj\\docs\\README.md";
#else
    const std::string doc1 = "/proj/docs/README.md";
#endif
    md::LinkTarget t = md::ResolveLink(doc1, "#install");
    CHECK(t.kind == md::LinkTarget::Kind::Anchor && t.anchor == "install");
    t = md::ResolveLink(doc1, "https://example.com/x");
    CHECK(t.kind == md::LinkTarget::Kind::Web);
    t = md::ResolveLink(doc1, "mailto:someone@example.com");
    CHECK(t.kind == md::LinkTarget::Kind::Unsupported);
    t = md::ResolveLink(doc1, "../src/My%20File.md#top");
    CHECK(t.kind == md::LinkTarget::Kind::File);
    CHECK_EQ(t.anchor, std::string("top"));
#ifdef _WIN32
    CHECK_EQ(t.path, std::string("C:\\proj\\src\\My File.md"));
    CHECK_EQ(md::ResolveImagePath(doc1, "img/a.png"), std::string("C:\\proj\\docs\\img\\a.png"));
#else
    CHECK_EQ(t.path, std::string("/proj/src/My File.md"));
    CHECK_EQ(md::ResolveImagePath(doc1, "img/a.png"), std::string("/proj/docs/img/a.png"));
    CHECK_EQ(md::ResolveImagePath(doc1, "file:///tmp/b.png"), std::string("/tmp/b.png"));
#endif
    CHECK(md::ResolveImagePath(doc1, "https://img.shields.io/x.svg").empty());
}

void TestPdf()
{
    namespace pdf = app::pdf;
    CHECK(pdf::IsPdf("pdf"));
    CHECK(!pdf::IsPdf("ps"));

    // Geometry: pages stack with a gap, the widest sets the width, fit
    // width fills the view, and zoom about a point keeps it still.
    pdf::ViewState view;
    view.pages = { { 612, 792 }, { 842, 595 } };
    view.zoom = 1.0f;
    view.gap = 10;
    view.margin = 20;
    const pdf::Layout layout = pdf::LayoutPages(view, 1.0f);
    CHECK_EQ(layout.pages.size(), (size_t)2);
    CHECK_EQ(layout.pages[0].rect.w, std::round(612 * pdf::kPointsToPixels));
    CHECK_EQ(layout.pages[1].rect.y, layout.pages[0].rect.y + layout.pages[0].rect.h + 10);
    CHECK_EQ(layout.width, std::round(842 * pdf::kPointsToPixels) + 40);
    const float fit = pdf::FitZoom(view, 1000, 800, 1.0f, pdf::FitMode::Width);
    CHECK(std::fabs(842 * pdf::kPointsToPixels * fit - (1000 - 40)) < 0.5f);
    CHECK_EQ(pdf::PageAt(layout, layout.pages[1].rect.y, 300), 1);
    CHECK_EQ(pdf::ZoomStep(1.0f, true), 1.1f);
    CHECK_EQ(pdf::ZoomStep(1.0f, false), 0.9f);
    CHECK_EQ(pdf::ScrollAfterZoom(100, 50, 1.0f, 2.0f), 250.0f);
    const pdf::RectF r = pdf::RotateNormalized({ 0.1f, 0.2f, 0.3f, 0.1f }, 90);
    CHECK(std::fabs(r.x - 0.7f) < 1e-5f && std::fabs(r.y - 0.1f) < 1e-5f);

    // The engine, on a PDF made in memory. The document's destructor takes
    // the lock itself, so it outlives the lock here.
    platform::PdfDocument doc;
    std::lock_guard<std::mutex> lock(platform::PdfLock());
    std::string error;
    CHECK(!doc.LoadMemory("not a pdf", "", error));
    CHECK(!error.empty());
    CHECK(doc.LoadMemory(testpdf::Make(), "", error));
    CHECK_EQ(doc.PageCount(), 2);
    const std::vector<pdf::PageSize> sizes = doc.PageSizes();
    CHECK(sizes.size() == 2 && sizes[1].width == 842 && sizes[1].height == 595);
    std::vector<unsigned char> rgba;
    CHECK(doc.Render(0, 102, 132, 0, rgba, error));
    CHECK_EQ(rgba.size(), (size_t)102 * 132 * 4);
    // White paper with text on it: grey at this size, but not white.
    bool inked = false;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
        if (rgba[i] < 160 && rgba[i + 1] < 160 && rgba[i + 2] < 160 && rgba[i + 3] == 255) inked = true;
    CHECK(inked);
    CHECK(rgba[0] == 255 && rgba[1] == 255 && rgba[2] == 255);
    const std::vector<pdf::OutlineItem> outline = doc.Outline();
    CHECK(outline.size() == 2 && outline[0].title == "Start" && outline[1].page == 1);
    const std::vector<pdf::LinkBox> links = doc.Links(0);
    CHECK_EQ(links.size(), (size_t)2);
    bool internal = false, web = false;
    for (const pdf::LinkBox& l : links)
        {
        if (l.page == 1) internal = true;
        if (l.uri == "https://example.com/") web = true;
        }
    CHECK(internal);
    CHECK(web);
    std::vector<pdf::SearchHit> hits;
    CHECK(doc.Search(0, "FOX", false, hits));
    CHECK(doc.Search(1, "fox", false, hits));
    CHECK_EQ(hits.size(), (size_t)2);
    hits.clear();
    CHECK(doc.Search(0, "FOX", true, hits));
    CHECK(hits.empty());
    CHECK(doc.PageText(0).find("Hello from davesplorer") != std::string::npos);
}
#ifdef _WIN32
void TestFindFilesArguments()
{
    struct Case { std::string scope, query; };
    for (const auto& item : {Case{"", ""}, Case{"C:\\", "*.txt"},
         Case{"C:\\test folder\\caf\u00e9", "a \\\"quoted\\\" *?"}, Case{"C:\\", "backslash\\"}})
    {
        const auto cmd = L"davesplorer.exe " + platform::FindFilesArguments(item.scope, item.query);
        int argc = 0;
        wchar_t** args = CommandLineToArgvW(cmd.c_str(), &argc);
        CHECK(args && argc == 4);
        if (args && argc == 4)
        {
            CHECK_EQ(platform::WideToUtf8(args[1]), "--find-files");
            CHECK_EQ(platform::WideToUtf8(args[2]), item.scope);
            CHECK_EQ(platform::WideToUtf8(args[3]), item.query);
        }
        LocalFree(args);
    }
}
#endif

void TestIndexedSearch()
{
    TempDir tmp("find");
    const auto sub = tmp.dir("documents");
    const auto nested = app::JoinPath(sub, "Note-\u00e9.txt");
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(nested.c_str()))) << "nested";
    const auto top = tmp.file("note-a.TXT", "a");

    search::SearchEngine engine;
    auto await = [&] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(2);
        auto status = engine.Poll();
        while (status.busy && std::chrono::steady_clock::now() < until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            status = engine.Poll();
        }
        CHECK(!status.busy);
        CHECK(status.error.empty());
        CHECK(status.results != nullptr);
        return status.results;
    };
    engine.Submit({tmp.path}, "*");
    engine.Submit({tmp.path}, "NOTE-?.txt", {search::Column::Size, false});
    auto first = await();
    if (!first) return;
    CHECK_EQ(first->rows.size(), 2u);
    const std::string expected = nested + search::kExportLineEnding + top + search::kExportLineEnding;
    CHECK_EQ(search::BuildPathList(*first->index, first->rows), expected);
    const auto exported = app::JoinPath(tmp.path, "saved results.txt");
    std::string error;
    CHECK(search::WritePathList(exported, *first->index, first->rows, error));
    std::ifstream file(std::filesystem::path(reinterpret_cast<const char8_t*>(exported.c_str())), std::ios::binary);
    CHECK_EQ(std::string(std::istreambuf_iterator<char>(file), {}), expected);
    engine.Submit({sub}, "documents");
    auto scoped = await();
    if (!scoped) return;
    CHECK(scoped->rows.empty());
    CHECK(scoped->index == first->index);
    engine.Submit({sub}, "*.TXT");
    scoped = await();
    if (!scoped) return;
    CHECK_EQ(search::BuildPathList(*scoped->index, scoped->rows), nested + search::kExportLineEnding);

    engine.Submit({tmp.path}, "saved");
    auto before = await();
    if (!before) return;
    CHECK(before->rows.empty());
    engine.Submit({tmp.path}, "saved", {}, true);
    auto refreshed = await();
    if (!refreshed) return;
    CHECK_EQ(search::BuildPathList(*refreshed->index, refreshed->rows), exported + search::kExportLineEnding);
    // A Save dialog opened before the rescan can still export its original rows.
    CHECK_EQ(search::BuildPathList(*first->index, first->rows), expected);
    engine.Submit({tmp.path}, "");
    CHECK(!engine.Poll().busy);
    CHECK(!engine.Poll().results);
}

} // namespace

#if defined(__linux__) || defined(__APPLE__)
// Extracting archives, against the real disk. The archives are written by
// libarchive on the spot; 7-Zip's part runs only where 7-Zip is installed.
void TestExtract()
{
    // Which names are offered, and the folder each unpacks into.
    CHECK(app::IsArchiveName("a.zip"));
    CHECK(app::IsArchiveName("A.ZIP"));
    CHECK(app::IsArchiveName("src.tar.gz"));
    CHECK(app::IsArchiveName("x.7z"));
    CHECK(app::IsArchiveName("x.rar"));
    CHECK(app::IsArchiveName("notes.txt.gz"));
    CHECK(app::IsArchiveName("disk.iso"));
    CHECK(!app::IsArchiveName("report.docx"));
    CHECK(!app::IsArchiveName("libfoo.a"));
    CHECK(!app::IsArchiveName("zip"));
    CHECK(!app::IsArchiveName(".zip"));
    CHECK(!app::IsArchiveName("folder"));
    CHECK_EQ(app::ArchiveStem("photos.tar.gz"), std::string("photos"));
    CHECK_EQ(app::ArchiveStem("Photos.TGZ"), std::string("Photos"));
    CHECK_EQ(app::ArchiveStem("notes.zip"), std::string("notes"));
    CHECK_EQ(app::ArchiveStem("v1.2.zip"), std::string("v1.2"));
    CHECK_EQ(app::ArchiveStem("plain"), std::string("plain"));

    TempDir tmp("extract");
    namespace fs = std::filesystem;
    auto at = [&](const std::string& rel) { return app::JoinPath(tmp.path, rel); };
    auto read = [&](const std::string& rel) { return ReadAll(fs::path(at(rel))); };
    auto stagingLeft = [&](const std::string& dir) {
        std::error_code ec;
        for (const fs::directory_entry& e : fs::directory_iterator(dir, ec))
            if (e.path().filename().string().rfind(".davesplorer-extract-", 0) == 0) return true;
        return false;
    };
    const std::atomic<bool> noCancel{ false };
    app::ExtractQuestions none;

    // A zip with several things at the top unpacks into a folder named
    // after it, and again into "name (2)".
    const std::string zip = at("bundle.zip");
    CHECK(testarchive::Write(zip, "zip", nullptr, {
        { "a.txt", "alpha" }, { "docs", "", 'd' }, { "docs/b.txt", "bravo" }, { "./c.txt", "charlie" } }));
    app::ExtractOutcome out = app::ExtractNow({ zip, tmp.path, true }, none, noCancel);
    CHECK(out.ok);
    CHECK(out.error.empty());
    CHECK_EQ(out.placed.size(), (size_t)1);
    CHECK_EQ(read("bundle/a.txt"), std::string("alpha"));
    CHECK_EQ(read("bundle/docs/b.txt"), std::string("bravo"));
    CHECK_EQ(read("bundle/c.txt"), std::string("charlie"));
    out = app::ExtractNow({ zip, tmp.path, true }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("bundle (2)/a.txt"), std::string("alpha"));
    CHECK(!stagingLeft(tmp.path));

    // One folder and nothing else is not nested twice.
    const std::string tgz = at("release.tar.gz");
    CHECK(testarchive::Write(tgz, "gnutar", "gzip", { { "proj/", "", 'd' }, { "proj/main.c", "int main;" }, { "proj/sub/x", "x" } }));
    out = app::ExtractNow({ tgz, tmp.path, true }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("proj/main.c"), std::string("int main;"));
    CHECK_EQ(read("proj/sub/x"), std::string("x"));
    CHECK(!platform::PathExists(at("release")));
    out = app::ExtractNow({ tgz, tmp.path, true }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("proj (2)/main.c"), std::string("int main;"));

    // 7z, beside the archive.
    const std::string here = tmp.dir("here");
    const std::string sevenZ = app::JoinPath(here, "pack.7z");
    CHECK(testarchive::Write(sevenZ, "7zip", nullptr, { { "seven.txt", "seven" }, { "deep/er.txt", "er" } }));
    out = app::ExtractNow({ sevenZ, here, false }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("here/seven.txt"), std::string("seven"));
    CHECK_EQ(read("here/deep/er.txt"), std::string("er"));

    // A bare .gz holds one file, named after the archive.
    const std::string gz = app::JoinPath(here, "notes.txt.gz");
    CHECK(testarchive::Write(gz, "raw", "gzip", { { "data", "just notes" } }));
    out = app::ExtractNow({ gz, here, false }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("here/notes.txt"), std::string("just notes"));

    // Names already taken: asked once, with the names, and each answer
    // does what it says.
    const std::string clash = tmp.dir("clash");
    const std::string clashZip = app::JoinPath(clash, "c.zip");
    CHECK(testarchive::Write(clashZip, "zip", nullptr, { { "a.txt", "new" }, { "fresh.txt", "fresh" } }));
    tmp.file("clash/a.txt", "old");
    std::vector<std::string> askedAbout;
    auto answer = [&](app::ConflictChoice c) {
        app::ExtractQuestions q;
        q.conflict = [&askedAbout, c](const std::vector<std::string>& names) { askedAbout = names; return c; };
        return q;
    };
    out = app::ExtractNow({ clashZip, clash, false }, answer(app::ConflictChoice::Cancel), noCancel);
    CHECK(out.cancelled);
    CHECK_EQ(askedAbout.size(), (size_t)1);
    CHECK_EQ(askedAbout[0], std::string("a.txt"));
    CHECK(!platform::PathExists(at("clash/fresh.txt")));
    CHECK(!stagingLeft(clash));
    out = app::ExtractNow({ clashZip, clash, false }, answer(app::ConflictChoice::Skip), noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("clash/a.txt"), std::string("old"));
    CHECK_EQ(read("clash/fresh.txt"), std::string("fresh"));
    std::string error;
    CHECK(platform::DeletePermanently({ at("clash/fresh.txt") }, error));
    out = app::ExtractNow({ clashZip, clash, false }, answer(app::ConflictChoice::KeepBoth), noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("clash/a.txt"), std::string("old"));
    CHECK_EQ(read("clash/a (2).txt"), std::string("new"));
    out = app::ExtractNow({ clashZip, clash, false }, answer(app::ConflictChoice::Replace), noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("clash/a.txt"), std::string("new"));
    CHECK_EQ(out.replaced.size(), (size_t)2);   // a.txt and fresh.txt, both there from before
    CHECK(!stagingLeft(clash));

    // A passphrase: asked for, a wrong one asked for again, the right one
    // unpacks. Saying no leaves nothing behind.
    const std::string locked = tmp.dir("locked");
    const std::string secret = app::JoinPath(locked, "secret.zip");
    CHECK(testarchive::Write(secret, "zip", nullptr, { { "s.txt", "classified" } }, "hunter2"));
    std::vector<bool> wrongs;
    app::ExtractQuestions pq;
    pq.passphrase = [&](bool wrong, std::string& p) {
        wrongs.push_back(wrong);
        p = wrongs.size() == 1 ? "nope" : "hunter2";
        return true;
    };
    out = app::ExtractNow({ secret, locked, false }, pq, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("locked/s.txt"), std::string("classified"));
    CHECK_EQ(wrongs.size(), (size_t)2);
    if (wrongs.size() == 2) CHECK(!wrongs[0] && wrongs[1]);
    CHECK(platform::DeletePermanently({ at("locked/s.txt") }, error));
    pq.passphrase = [](bool, std::string&) { return false; };
    out = app::ExtractNow({ secret, locked, false }, pq, noCancel);
    CHECK(out.cancelled);
    CHECK(!platform::PathExists(at("locked/s.txt")));
    CHECK(!stagingLeft(locked));

    // Nothing lands outside the destination: not "..", not an absolute
    // path, not a file written through a link pointing out.
    const std::string jail = tmp.dir("jail");
    const std::string evil = app::JoinPath(jail, "evil.tar");
    CHECK(testarchive::Write(evil, "gnutar", nullptr, {
        { "ok.txt", "fine" },
        { "../../dotdot.txt", "escaped" },
        { at("absolute.txt"), "escaped" },
        { "out", tmp.path, 'l' },
        { "out/through-link.txt", "escaped" } }));
    out = app::ExtractNow({ evil, jail, false }, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("jail/ok.txt"), std::string("fine"));
    CHECK(!platform::PathExists(at("dotdot.txt")));
    CHECK(!platform::PathExists(app::JoinPath(fs::path(tmp.path).parent_path().string(), "dotdot.txt")));
    CHECK(!platform::PathExists(at("absolute.txt")));
    CHECK(!platform::PathExists(at("through-link.txt")));
    CHECK(out.note.find("outside") != std::string::npos);
    CHECK(!stagingLeft(jail));

    // Cancelled before it starts: nothing at all.
    const std::string stop = tmp.dir("stop");
    const std::string stopZip = app::JoinPath(stop, "s.zip");
    CHECK(testarchive::Write(stopZip, "zip", nullptr, { { "s.txt", "s" } }));
    const std::atomic<bool> cancelled{ true };
    out = app::ExtractNow({ stopZip, stop, true }, none, cancelled);
    CHECK(out.cancelled);
    CHECK(!platform::PathExists(at("stop/s")));
    CHECK(!stagingLeft(stop));

    // Cancelled part way through: what was unpacked so far is thrown away.
    std::string noise(4 << 20, '\0');
    for (size_t i = 0; i < noise.size(); ++i) noise[i] = (char)((i * 2654435761u) >> 13);
    const std::string bigZip = app::JoinPath(stop, "big.zip");
    CHECK(testarchive::Write(bigZip, "zip", nullptr, { { "first.bin", noise }, { "second.bin", noise } }));
    std::atomic<bool> midway{ false };
    int progressCalls = 0;
    app::ExtractQuestions cq;
    cq.progress = [&](float f) {
        ++progressCalls;
        if (f > 0.0f && f < 1.0f) midway = true;
    };
    out = app::ExtractNow({ bigZip, stop, true }, cq, midway);
    CHECK(out.cancelled);
    CHECK(progressCalls >= 1);
    CHECK(!platform::PathExists(at("stop/big")));
    CHECK(!stagingLeft(stop));

    // Not an archive at all, whatever its name says.
    const std::string fake = tmp.file("fake.zip", "this is just text");
    out = app::ExtractNow({ fake, tmp.path, true }, none, noCancel);
    CHECK(!out.ok);
    CHECK(!out.error.empty());
    CHECK(!platform::PathExists(at("fake")));
    if (platform::SevenZipProgram().empty())
        {
        // Only 7-Zip reads a disk image; without it, it says so.
        const std::string wim = tmp.file("image.wim", "not really");
        out = app::ExtractNow({ wim, tmp.path, true }, none, noCancel);
        CHECK(!out.ok);
        CHECK(out.error.find("7-Zip") != std::string::npos);
        }

    // Archives inside archives, each into its own folder, and every
    // archive put away in "zipped-originals" beside where it was.
    const std::string nest = tmp.dir("nest");
    const std::string deepTgz = app::JoinPath(nest, "deep.tar.gz");
    CHECK(testarchive::Write(deepTgz, "gnutar", "gzip", { { "bottom.txt", "bottom" } }));
    const std::string innerZip = app::JoinPath(nest, "inner.zip");
    CHECK(testarchive::Write(innerZip, "zip", nullptr, { { "middle.txt", "middle" }, { "deep.tar.gz", ReadAll(fs::path(deepTgz)) } }));
    const std::string outerZip = app::JoinPath(nest, "outer.zip");
    CHECK(testarchive::Write(outerZip, "zip", nullptr, { { "top.txt", "top" }, { "inner.zip", ReadAll(fs::path(innerZip)) } }));
    CHECK(platform::DeletePermanently({ deepTgz, innerZip }, error));
    app::ExtractRequest nested(outerZip, nest, true);
    nested.nested = true;
    nested.originalsFolder = "zipped-originals";
    std::vector<std::string> startedOn;
    app::ExtractQuestions nq;
    nq.started = [&](const std::string& a) { startedOn.push_back(app::PathName(a)); };
    out = app::ExtractNow(nested, nq, noCancel);
    CHECK(out.ok);
    CHECK_EQ(out.nestedExtracted, (size_t)2);
    CHECK_EQ(read("nest/outer/top.txt"), std::string("top"));
    CHECK_EQ(read("nest/outer/inner/middle.txt"), std::string("middle"));
    CHECK_EQ(read("nest/outer/inner/deep/bottom.txt"), std::string("bottom"));
    CHECK(platform::PathExists(at("nest/outer/zipped-originals/inner.zip")));
    CHECK(platform::PathExists(at("nest/outer/inner/zipped-originals/deep.tar.gz")));
    CHECK(!platform::PathExists(at("nest/outer/inner.zip")));
    CHECK(platform::PathExists(at("nest/zipped-originals/outer.zip")));
    CHECK(!platform::PathExists(outerZip));
    CHECK_EQ(out.movedFrom, outerZip);
    CHECK_EQ(out.movedTo, at("nest/zipped-originals/outer.zip"));
    CHECK_EQ(startedOn.size(), (size_t)2);
    CHECK_EQ(out.placed.size(), (size_t)1);

    // Undo takes the unpacked folder away first, then brings the archive
    // back from zipped-originals.
    {
    app::AppState undoState;
    app::FinishExtract(undoState, nested, out);
    CHECK_EQ(undoState.undoHistory.size(), (size_t)2);
    if (undoState.undoHistory.size() == 2)
        {
        CHECK(undoState.undoHistory[0].kind == app::UndoKind::Move);
        CHECK(undoState.undoHistory[1].kind == app::UndoKind::Extract);
        CHECK(undoState.statusMessage.find("2 archives inside") != std::string::npos);
        CHECK(app::Undo(undoState, 1, error));
        CHECK(!platform::PathExists(at("nest/outer")));
        CHECK(app::Undo(undoState, 0, error));
        CHECK(platform::PathExists(outerZip));
        CHECK(!platform::PathExists(at("nest/zipped-originals/outer.zip")));
        }
    }

    // Extracted here, an archive at the top lands beside the others: its
    // folder is in what Undo knows of, and so is where it was put away.
    const std::string flat = tmp.dir("flat");
    const std::string flatInner = app::JoinPath(flat, "in.zip");
    CHECK(testarchive::Write(flatInner, "zip", nullptr, { { "x.txt", "x" } }));
    const std::string flatOuter = app::JoinPath(flat, "out.zip");
    CHECK(testarchive::Write(flatOuter, "zip", nullptr, { { "in.zip", ReadAll(fs::path(flatInner)) } }));
    CHECK(platform::DeletePermanently({ flatInner }, error));
    app::ExtractRequest flatHere(flatOuter, flat, false);
    flatHere.nested = true;
    flatHere.originalsFolder = "zipped-originals";
    out = app::ExtractNow(flatHere, none, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("flat/in/x.txt"), std::string("x"));
    CHECK(platform::PathExists(at("flat/zipped-originals/in.zip")));
    CHECK(platform::PathExists(at("flat/zipped-originals/out.zip")));
    CHECK(std::find(out.placed.begin(), out.placed.end(), at("flat/in")) != out.placed.end());
    CHECK(std::find(out.placed.begin(), out.placed.end(), at("flat/zipped-originals/in.zip")) != out.placed.end());

    // An archive already in zipped-originals stays there when extracted
    // again, and the settings decide what a request asks for.
    out = app::ExtractNow(app::ExtractRequest(at("flat/zipped-originals/out.zip"), flat, true), none, noCancel);
    CHECK(out.ok);
    {
    app::ExtractRequest again(at("flat/zipped-originals/out.zip"), flat, true);
    again.originalsFolder = "zipped-originals";
    out = app::ExtractNow(again, none, noCancel);
    CHECK(out.ok);
    CHECK(out.movedTo.empty());
    CHECK(platform::PathExists(at("flat/zipped-originals/out.zip")));
    }
    app::Settings es;
    CHECK(app::MakeExtractRequest(es, zip, tmp.path, true).originalsFolder.empty());
    CHECK(!app::MakeExtractRequest(es, zip, tmp.path, true).nested);
    es.moveOriginals = true;
    es.extractNested = true;
    es.originalsFolder = "done";
    CHECK_EQ(app::MakeExtractRequest(es, zip, tmp.path, true).originalsFolder, std::string("done"));
    CHECK(app::MakeExtractRequest(es, zip, tmp.path, true).nested);

    // Recorded for Undo, which sends what was unpacked to the Recycle Bin.
    app::AppState state;
    const std::string undoDir = tmp.dir("undo");
    const std::string undoZip = app::JoinPath(undoDir, "u.zip");
    CHECK(testarchive::Write(undoZip, "zip", nullptr, { { "u1.txt", "1" }, { "u2.txt", "2" } }));
    const app::ExtractRequest undoRequest{ undoZip, undoDir, false };
    out = app::ExtractNow(undoRequest, none, noCancel);
    app::FinishExtract(state, undoRequest, out);
    CHECK_EQ(state.undoHistory.size(), (size_t)1);
    if (!state.undoHistory.empty())
        {
        CHECK(state.undoHistory.back().kind == app::UndoKind::Extract);
        CHECK(app::UndoQuestion(state, state.undoHistory.back()).find("extracted from 'u.zip'") != std::string::npos);
        CHECK(app::Undo(state, 0, error));
        }
    CHECK(!platform::PathExists(app::JoinPath(undoDir, "u1.txt")));
    CHECK(!platform::PathExists(app::JoinPath(undoDir, "u2.txt")));
    CHECK(platform::PathExists(undoZip));

    // The background job: it asks, waits for the answer, finishes, and
    // the interface's tick records it.
    auto waitFor = [](auto done) {
        for (int i = 0; i < 1000 && !done(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        return done();
    };
    const std::string jobDir = tmp.dir("job");
    const std::string jobZip = app::JoinPath(jobDir, "job.zip");
    CHECK(testarchive::Write(jobZip, "zip", nullptr, { { "j.txt", "job" } }, "pw"));
    app::extractjob::Start({ { jobZip, jobDir, true } });
    CHECK(app::extractjob::Poll().stage != app::extractjob::Stage::Idle);
    CHECK(waitFor([] { return app::extractjob::Poll().stage == app::extractjob::Stage::NeedPassphrase; }));
    CHECK(!app::extractjob::Poll().wrongPassphrase);
    app::extractjob::AnswerPassphrase(true, "pw");
    CHECK(waitFor([] { return app::extractjob::Poll().stage == app::extractjob::Stage::Idle; }));
    std::vector<std::string> messages;
    app::extractjob::Tick(state, messages);
    CHECK(messages.empty());
    CHECK_EQ(read("job/job/j.txt"), std::string("job"));
    CHECK_EQ(state.undoHistory.size(), (size_t)1);
    // Cancelled while it waits for a passphrase: nothing recorded.
    app::extractjob::Start({ { jobZip, jobDir, true } });
    CHECK(waitFor([] { return app::extractjob::Poll().stage == app::extractjob::Stage::NeedPassphrase; }));
    app::extractjob::Cancel();
    CHECK(waitFor([] { return app::extractjob::Poll().stage == app::extractjob::Stage::Idle; }));
    app::extractjob::Tick(state, messages);
    CHECK(messages.empty());
    CHECK(!platform::PathExists(at("job/job (2)")));
    CHECK(!stagingLeft(jobDir));
    app::extractjob::Shutdown();

    // 7-Zip's part: an encrypted 7z, names and all, which libarchive
    // cannot open.
    const std::string sevenZip = platform::SevenZipProgram();
    if (sevenZip.empty())
        {
        std::printf("note: 7-Zip not installed; its tests were skipped\n");
        return;
        }
    const std::string sz = tmp.dir("sz");
    tmp.file("sz/plain.txt", "behind a passphrase");
    const std::string encrypted = app::JoinPath(sz, "enc.7z");
    const std::string cmd = "cd '" + sz + "' && '" + sevenZip + "' a -bso0 -bsp0 -pSECRET -mhe=on enc.7z plain.txt";
    CHECK(std::system(cmd.c_str()) == 0);
    CHECK(platform::DeletePermanently({ app::JoinPath(sz, "plain.txt") }, error));
    platform::ArchiveListing listing;
    platform::ArchiveFailure why{};
    CHECK(!platform::ListArchive(encrypted, "", listing, why, error));
    CHECK(why == platform::ArchiveFailure::NeedPassphrase);
    wrongs.clear();
    pq.passphrase = [&](bool wrong, std::string& p) {
        wrongs.push_back(wrong);
        p = wrongs.size() == 1 ? "wrong" : "SECRET";
        return true;
    };
    out = app::ExtractNow({ encrypted, sz, true }, pq, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("sz/enc/plain.txt"), std::string("behind a passphrase"));
    CHECK_EQ(wrongs.size(), (size_t)2);
    CHECK(!stagingLeft(sz));
    // Names in the clear and contents encrypted: asked for before
    // anything is unpacked, and not told it was wrong the first time.
    tmp.file("sz/open-names.txt", "names visible");
    const std::string dataOnly = app::JoinPath(sz, "data-only.7z");
    const std::string dataCmd = "cd '" + sz + "' && '" + sevenZip + "' a -bso0 -bsp0 -pSECRET data-only.7z open-names.txt";
    CHECK(std::system(dataCmd.c_str()) == 0);
    CHECK(platform::DeletePermanently({ app::JoinPath(sz, "open-names.txt") }, error));
    wrongs.clear();
    out = app::ExtractNow({ dataOnly, sz, false }, pq, noCancel);
    CHECK(out.ok);
    CHECK_EQ(read("sz/open-names.txt"), std::string("names visible"));
    CHECK_EQ(wrongs.size(), (size_t)2);
    if (wrongs.size() == 2) CHECK(!wrongs[0] && wrongs[1]);

    // A format only 7-Zip reads: a WIM image it made itself.
    tmp.file("sz/inwim.txt", "wim");
    const std::string wimCmd = "cd '" + sz + "' && '" + sevenZip + "' a -bso0 -bsp0 -twim img.wim inwim.txt";
    if (std::system(wimCmd.c_str()) == 0)
        {
        CHECK(platform::DeletePermanently({ app::JoinPath(sz, "inwim.txt") }, error));
        out = app::ExtractNow({ app::JoinPath(sz, "img.wim"), sz, false }, none, noCancel);
        CHECK(out.ok);
        CHECK_EQ(read("sz/inwim.txt"), std::string("wim"));
        }
}
#endif

#ifndef _WIN32
// Ticks as the frame loop does until the tab has this many entries, or a
// few seconds have gone: the platform reports a change when it gets to it.
bool TickUntilEntries(app::AppState& state, const app::Tab& tab, size_t count)
{
    for (int i = 0; i < 500; ++i)
        {
        app::TickAppState(state);
        if (tab.entries.size() == count && !tab.changedOutside) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    return false;
}

// What another program does to a folder shows up without a refresh, and
// without disturbing the view.
void TestFolderChanges()
{
    TempDir tmp("watch");
    tmp.file("alpha.txt", "aaa");
    const std::string sub = tmp.dir("sub");
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(app::JoinPath(sub, "inner.txt").c_str()))) << "i";

    app::AppState state;
    app::InitAppState(state, tmp.path);
    state.tabs.clear();
    app::OpenTab(state, tmp.path);
    app::Tab& tab = state.active();
    app::TickAppState(state);
    CHECK_EQ(tab.entries.size(), (size_t)2);
    CHECK_EQ(state.watchedFolders.size(), (size_t)1);

    auto entry = [&](const char* name) {
        for (size_t i = 0; i < tab.entries.size(); ++i)
            if (tab.entries[i].name == name) return (int)i;
        return -1;
    };
    tab.selected[(size_t)entry("alpha.txt")] = 1;
    tab.focused = entry("alpha.txt");

    // A new file, then a new folder.
    const uint64_t loud = tab.listingGeneration;
    tmp.file("beta.txt", "bbb");
    CHECK(TickUntilEntries(state, tab, 3));
    CHECK(entry("beta.txt") >= 0);
    CHECK(tab.listingGeneration > loud);
    CHECK_EQ(tab.quietGeneration, tab.listingGeneration);   // the list is not scrolled
    CHECK_EQ(app::SelectedCount(tab), 1);
    CHECK_EQ(tab.focused, entry("alpha.txt"));
    CHECK(state.outsideChanges > 0);
    tmp.dir("made");
    CHECK(TickUntilEntries(state, tab, 4));
    CHECK(entry("made") >= 0);

    // A folder opened in place is watched too, and stays open.
    app::ExpandEntry(tab, state.settings, entry("sub"));
    PumpUntilQuiet(state);
    CHECK_EQ(tab.entries.size(), (size_t)5);
    app::TickAppState(state);
    CHECK_EQ(state.watchedFolders.size(), (size_t)2);
    std::ofstream(std::filesystem::path(reinterpret_cast<const char8_t*>(app::JoinPath(sub, "second.txt").c_str()))) << "s";
    CHECK(TickUntilEntries(state, tab, 6));
    CHECK(tab.nodes[(size_t)entry("sub")].expanded);
    CHECK_EQ(tab.nodes[(size_t)entry("second.txt")].parent, entry("sub"));
    CHECK_EQ(tab.visible.size(), (size_t)6);
    CHECK_EQ(app::SelectedCount(tab), 1);

    // Something removed goes as well.
    std::string error;
    CHECK(platform::DeletePermanently({ app::JoinPath(tmp.path, "beta.txt") }, error));
    CHECK(TickUntilEntries(state, tab, 5));
    CHECK_EQ(entry("beta.txt"), -1);

    // While the interface is using the listing the reload waits.
    state.holdChangeReloads = true;
    tmp.file("gamma.txt", "ggg");
    for (int i = 0; i < 500 && !tab.changedOutside; ++i)
        {
        app::TickAppState(state);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    CHECK(tab.changedOutside);
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    app::TickAppState(state);
    CHECK_EQ(tab.entries.size(), (size_t)5);
    state.holdChangeReloads = false;
    CHECK(TickUntilEntries(state, tab, 6));
    CHECK(entry("gamma.txt") >= 0);

    // Minimized, nothing is watched; what changed meanwhile is there on
    // the way back.
    app::PauseFolderWatching(state);
    CHECK(state.watchedFolders.empty());
    tmp.file("delta.txt", "ddd");
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    CHECK_EQ(tab.entries.size(), (size_t)6);
    CHECK(TickUntilEntries(state, tab, 7));
    CHECK(entry("delta.txt") >= 0);
    CHECK_EQ(tab.quietGeneration, tab.listingGeneration);
    CHECK_EQ(state.watchedFolders.size(), (size_t)2);

    // An ordinary refresh still starts the list from the top.
    app::Refresh(tab);
    app::TickAppState(state);
    CHECK(tab.quietGeneration != tab.listingGeneration);

    // Going elsewhere moves the watch with the view.
    std::string ignored;
    CHECK(app::NavigateTo(tab, sub, ignored));
    app::TickAppState(state);
    CHECK_EQ(state.watchedFolders.size(), (size_t)1);
    CHECK_EQ(state.watchedFolders[0], sub);
    platform::WatchFolders({});
}
#endif

int main()
{
#ifndef _WIN32
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
#endif
    TestPathUtil();
    TestFormat();
#ifndef _WIN32
    TestUnixFileSystem();
#endif
#ifdef __linux__
    TestLinuxExecutables();
    TestProgramScan();
    TestLinuxDashPinning();
#endif
#ifdef __APPLE__
    TestMacProgramScan();
#endif
#if defined(__linux__) || defined(__APPLE__)
    TestExtract();
#endif
    TestSettings();
    TestNavigationAndListing();
#ifdef _WIN32
    TestFindFilesArguments();
#endif
    TestIndexedSearch();
    TestSelection();
    TestFileOps();
    TestClipboardAndDrop();
    TestUndo();
    TestShortcuts();
    TestImage();
    TestMarkdown();
    TestTextFile();
    TestPdf();
    TestAppState();
    TestPinsAndLayouts();
    TestGitRemotes();
    TestExpandedTree();
#ifndef _WIN32
    TestFolderChanges();
#endif
#ifdef __linux__
    TestFolderSizes();
#endif
    app::treescan::Shutdown();   // joins the folder-walking thread
    app::foldersize::Shutdown();
    app::programscan::Shutdown();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures;
}
