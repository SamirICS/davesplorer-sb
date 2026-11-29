#include "platform/Shell.h"
#import <AppKit/AppKit.h>
#import <QuickLookThumbnailing/QuickLookThumbnailing.h>
#include <filesystem>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace platform
{
namespace
{
NSURL* FileURL(const std::string& path)
{
    NSString* text = [NSString stringWithUTF8String:path.c_str()];
    return text ? [NSURL fileURLWithPath:text] : nil;
}
}
bool OpenWithShell(const std::string& path, std::string& error)
{
    @autoreleasepool
        {
        NSURL* url = FileURL(path);
        if (url && [[NSWorkspace sharedWorkspace] openURL:url]) { error.clear(); return true; }
        error = "Could not open '" + path + "'.";
        return false;
        }
}
bool OpenUrl(const std::string& url, std::string& error)
{
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0)
        {
        error = "Only web addresses can be opened: " + url;
        return false;
        }
    @autoreleasepool
        {
        NSString* text = [NSString stringWithUTF8String:url.c_str()];
        NSURL* target = text ? [NSURL URLWithString:text] : nil;
        if (target && [[NSWorkspace sharedWorkspace] openURL:target]) { error.clear(); return true; }
        error = "Could not open '" + url + "'.";
        return false;
        }
}
bool OpenFolderInExplorer(const std::string& folder, std::string& error)
{ return OpenWithShell(folder.empty() ? "/" : folder, error); }
bool ShowInExplorer(const std::string& path, std::string& error)
{
    @autoreleasepool
        {
        NSString* text = [NSString stringWithUTF8String:path.c_str()];
        // Rooted at the empty path so Finder reuses a window already showing
        // the parent, which is what selecting an item there normally does.
        if (text && [[NSWorkspace sharedWorkspace] selectFile:text inFileViewerRootedAtPath:@""])
            { error.clear(); return true; }
        }
    return OpenWithShell(std::filesystem::path(path).parent_path().string(), error);
}
bool OpenTerminalAt(const std::string& dir, std::string& error)
{
    @autoreleasepool
        {
        NSString* text = [NSString stringWithUTF8String:dir.c_str()];
        if (!text) { error = "Invalid folder path."; return false; }
        // Arguments go to the launcher as argv: a folder name must never be
        // read back as shell code.
        NSTask* task = [[NSTask alloc] init];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/open"];
        task.arguments = @[@"-a", @"Terminal", @"--", text];
        NSError* failure = nil;
        if ([task launchAndReturnError:&failure]) { error.clear(); return true; }
        error = failure ? failure.localizedDescription.UTF8String : "Could not open Terminal.";
        return false;
        }
}
bool RunInTerminal(const std::string& path, std::string& error)
{
    // Terminal runs a .command file it is handed. The program goes in as
    // $1 of a fixed script, never as text a shell parses: the script only
    // holds the path inside single quotes, with any quote in it escaped.
    // Once the program exits the script says how and leaves a shell open
    // in the program's folder. It deletes itself first.
    namespace fs = std::filesystem;
    std::string program = path;
    if (fs::path(path).extension() == ".app")
        {
        @autoreleasepool
            {
            NSString* text = [NSString stringWithUTF8String:path.c_str()];
            NSString* executable = text ? [NSBundle bundleWithPath:text].executablePath : nil;
            if (!executable) { error = "'" + path + "' has no program inside it."; return false; }
            program = executable.fileSystemRepresentation;
            }
        }
    auto quoted = [](const std::string& s) {
        std::string q = "'";
        for (char c : s) q += c == '\'' ? std::string("'\\''") : std::string(1, c);
        return q + "'";
    };
    std::error_code ec;
    const fs::path dir = fs::temp_directory_path(ec);
    if (ec) { error = ec.message(); return false; }
    char name[] = "davesplorer-run-XXXXXX.command";
    std::string scriptPath = (dir / name).string();
    const int fd = mkstemps(scriptPath.data(), 8);
    if (fd < 0) { error = std::strerror(errno); return false; }
    const std::string script =
        "#!/bin/sh\nrm -f -- \"$0\"\nset -- " + quoted(program) + "\n"
        "cd -- \"$(dirname -- \"$1\")\" && \"$1\"; s=$?; echo; echo \"[exited with status $s]\"; exec \"${SHELL:-/bin/sh}\" -l\n";
    const bool written = write(fd, script.data(), script.size()) == (ssize_t)script.size();
    fchmod(fd, 0700);
    close(fd);
    if (!written) { unlink(scriptPath.c_str()); error = "Could not write the launch script."; return false; }
    @autoreleasepool
        {
        NSTask* task = [[NSTask alloc] init];
        task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/open"];
        task.arguments = @[@"-a", @"Terminal", @"--", [NSString stringWithUTF8String:scriptPath.c_str()]];
        NSError* failure = nil;
        if ([task launchAndReturnError:&failure]) { error.clear(); return true; }
        unlink(scriptPath.c_str());
        error = failure ? failure.localizedDescription.UTF8String : "Could not open Terminal.";
        return false;
        }
}
bool RunExecutable(const std::string& path, const std::string& workingDir, std::string& error)
{
    // An .app is a bundle, not a program file; the workspace launches it.
    if (std::filesystem::path(path).extension() == ".app") return OpenWithShell(path, error);
    @autoreleasepool
        {
        NSString* text = [NSString stringWithUTF8String:path.c_str()];
        if (!text) { error = "Invalid program path."; return false; }
        const std::string dir = workingDir.empty() ? std::filesystem::path(path).parent_path().string() : workingDir;
        NSString* dirText = dir.empty() ? nil : [NSString stringWithUTF8String:dir.c_str()];
        // The program is the executable itself, with no arguments: nothing
        // here reaches a shell.
        NSTask* task = [[NSTask alloc] init];
        task.executableURL = [NSURL fileURLWithPath:text];
        if (dirText) task.currentDirectoryURL = [NSURL fileURLWithPath:dirText isDirectory:YES];
        NSError* failure = nil;
        if ([task launchAndReturnError:&failure]) { error.clear(); return true; }
        error = failure ? failure.localizedDescription.UTF8String : "Could not run '" + path + "'.";
        return false;
        }
}

// The Dock is not the dash: it has no supported interface to pin into, and
// the GNOME favourites list this is built on does not exist here.
bool CanPinApplications() { return false; }
bool IsPinned(const std::string&) { return false; }

bool PinApplication(const std::string&, std::string& error)
{
    error = "Pinning to the dash is only supported on the GNOME desktop.";
    return false;
}

bool UnpinApplication(const std::string& path, std::string& error) { return PinApplication(path, error); }

bool ShellThumbnail(const std::string& path, int maxDim, int& width, int& height,
                    std::vector<uint8_t>& rgba, std::string& error)
{
    @autoreleasepool
        {
        NSURL* url = FileURL(path);
        if (!url) { error = "Invalid path."; return false; }
        // Quick Look's thumbnail, the one Finder shows. The request is
        // asynchronous; this runs on a worker thread, so it just waits.
        QLThumbnailGenerationRequest* request = [[QLThumbnailGenerationRequest alloc]
            initWithFileAtURL:url size:CGSizeMake(maxDim, maxDim) scale:1.0
            representationTypes:QLThumbnailGenerationRequestRepresentationTypeThumbnail];
        __block CGImageRef image = nullptr;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [[QLThumbnailGenerator sharedGenerator] generateBestRepresentationForRequest:request
            completionHandler:^(QLThumbnailRepresentation* representation, NSError* failure) {
                (void)failure;
                if (representation && representation.CGImage) image = CGImageRetain(representation.CGImage);
                dispatch_semaphore_signal(done);
            }];
        // A thumbnailer that hangs must not hold up the rest of the queue;
        // if it answers after this, its image is simply not used.
        const bool answered = dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 10 * (int64_t)NSEC_PER_SEC)) == 0;
#if !__has_feature(objc_arc)
        [request release];
        dispatch_release(done);
#endif
        if (!answered || !image)
            {
            error = "No thumbnail for '" + path + "'.";
            return false;
            }

        width = (int)CGImageGetWidth(image);
        height = (int)CGImageGetHeight(image);
        rgba.assign((size_t)width * height * 4, 0);
        CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
        CGContextRef context = CGBitmapContextCreate(rgba.data(), (size_t)width, (size_t)height, 8, (size_t)width * 4, space,
                                                     (uint32_t)kCGImageAlphaPremultipliedLast | (uint32_t)kCGBitmapByteOrder32Big);
        CGColorSpaceRelease(space);
        if (context)
            {
            CGContextDrawImage(context, CGRectMake(0, 0, width, height), image);
            CGContextRelease(context);
            }
        CGImageRelease(image);
        if (!context || width <= 0 || height <= 0)
            {
            error = "Could not read the thumbnail of '" + path + "'.";
            return false;
            }
        error.clear();
        return true;
        }
}
}
