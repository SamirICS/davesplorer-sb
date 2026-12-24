# Davesplorer

A native C++20 file manager for Windows, Linux and macOS, built on SDL3 and
Dear ImGui (docking branch), with a Windows Explorer style interface. Windows
builds are portable folders; Linux and macOS builds use the desktop’s
filesystem, trash, and application associations.

## Linux

On Debian/Ubuntu, install the build dependencies if they are missing:

```sh
sudo apt install build-essential cmake ninja-build git pkg-config libglib2.0-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev \
  libxss-dev libxtst-dev libwayland-dev libxkbcommon-dev libdecor-0-dev \
  libegl1-mesa-dev libgl1-mesa-dev wayland-protocols libarchive-dev
```

`sudo apt install 7zip` is optional: with it, archives libarchive cannot open
(encrypted 7z and RAR, WIM, DMG, MSI, SquashFS...) extract too.

Use CMake 3.24+ and a compiler supporting C++20. The first configure downloads
SDL3, Dear ImGui, the test engine, md4c and the PDFium prebuilt (checked
against its SHA-256); subsequent builds reuse them.

```sh
./build.sh                         # configure, build, and run both test suites
./build/linux-release/stage/davesplorer
./build/linux-release/stage/davesplorer "$HOME/Downloads"
./build.sh debug                   # optional debug build
```

The equivalent manual commands are `cmake --preset linux-release`,
`cmake --build --preset linux-release`, and
`ctest --preset linux-release --output-on-failure`.

Both Wayland and X11 are supported. Assets are staged beside the executable;
settings and the dock layout live in `$XDG_CONFIG_HOME/davesplorer`
(default `~/.config/davesplorer`). Home and special folders follow the
Linux desktop configuration. “This PC” shows the root filesystem and mounted
volumes exposed by GIO, and follows them live: a USB disk mounted or
unmounted while Davesplorer is open appears or disappears on its own.

Linux paths are case-sensitive, use `/`, and preserve spaces and backslashes
in filenames. Delete uses the desktop trash through GIO; permanent deletion
requires the existing confirmation dialog. Copy and move reject existing
destination names without overwriting; copying into the same directory
creates a uniquely named copy. Linux does not yet provide the Windows shell’s
progress and conflict dialogs, and large operations run synchronously.

File cut/copy/paste offers GNOME and KDE clipboard formats and URI lists.
Incoming file drops and dragging between Davesplorer views are supported.
The tests use SDL’s dummy video driver so clipboard checks do not alter your
desktop clipboard. External desktop interoperability still depends on the
receiving application.

Dragging out works too: carry the selection past the window edge and drop it
on Files, the desktop, an editor, a terminal, or a browser — a web chat’s
message box takes it as an attachment. The items travel as a `text/uri-list`,
the format all of those read, and the receiving program does the copying.
A plain drag offers a copy; hold `Shift` to ask for a move, which a file
manager honours and a browser ignores. `Escape` cancels. On X11 this is an
XDND drag; on native Wayland it is the compositor’s own drag. GNOME before 48
lacks the protocol SDL wants for Wayland, so there Davesplorer runs under
XWayland, and Mutter carries the X11 drag over to Wayland programs such as
Firefox. A sandboxed (Flatpak) program sees the drop but may not be allowed
to read files outside its sandbox.

“Open in system file manager” uses the desktop’s folder handler; revealing
an item uses `org.freedesktop.FileManager1` with a folder-opening fallback.
“Open terminal here” finds an installed terminal launcher. The Windows
registration script and Explorer interceptor apply only to Windows.

“Pin to dash” adds the focused item to the GNOME dash — the GSettings key
`org.gnome.shell favorite-apps` — and reads “Unpin from dash” once it is
there. It works on a `.desktop` launcher and on any program the execute bit
makes runnable, the same files “Run” accepts. The dash names applications by
desktop ID rather than by path, so anything outside an applications directory
is put into `~/.local/share/applications` first: a launcher is copied under
its own name, and a plain program gets a generated entry named
`davesplorer-<program>.desktop`, prefixed so that pinning `~/bin/code` cannot
collide with the real `code.desktop`. An installed entry that is neither ours
nor already identical is never overwritten — the pin fails and says so.
Unpinning removes the dash entry but leaves the launcher on disk. GNOME is
the only desktop with a favourites list Davesplorer can write, so the menu
entry is greyed out everywhere else, including KDE Plasma, Windows and macOS.

## What it does (Windows feature reference)

- **Browse** drives and folders with a Windows Explorer layout: navigation
  pane on the left (Quick access, This PC, expandable drive tree), one or
  more folder views on the right, status bar underneath each. Everything
  docks and can be rearranged; **View > Reset layout** restores the default.
- **Shortcut bar** across the top: ten slots, each showing a red `+` until
  used. Clicking an empty slot pins the selected folder (or the folder being shown when
  nothing is selected); from then on the slot jumps the active view there,
  Ctrl+click opens it in a new view, and files can be dropped on it.
  Right-click a slot for Open, Open in new view, Assign, or Clear. Slots
  persist in `settings.ini`; **View > Shortcut bar** hides the bar.
- The native title bar and taskbar preview show the active folder's name,
  or **This PC** when browsing drives.
- **Address bar** with clickable breadcrumbs. Click the empty part (or
  `Ctrl+L`) to type a path. Deep paths collapse into a `...` menu.
- **Filter** the current folder as you type with `Ctrl+F`.
- **Find files** searches the current folder and its subfolders using LadyBugSearch's
  background filename index. Click the magnifying glass beside the filter or press
  `Ctrl+Shift+F`. Use **Search in** to switch to a drive or **This PC**, or **Browse**
  to pick another folder. Bare text matches anywhere in a name, including its
  extension. Use `*.txt`, `report*`, or `part?.csv` for wildcard matching.
  Matching folds ASCII and Latin-1 case. The index is a snapshot. **Rescan**
  (`F5`) picks up filesystem changes. Reopening Find files in the same window
  reuses its last completed index for searches in that scope.
- On Windows, choose **Search as administrator** in Find files and approve the
  UAC prompt. A new administrator window opens with the same scope and pattern.
  It reads the NTFS master file table for local folders and drives and returns
  matches within the selected scope. The status shows **MFT** after a successful
  fast scan. Network shares, other filesystems and unavailable volumes use the
  directory walker. Ordinary Davesplorer launches keep their usual permissions.
- Sort search results by name, containing folder, size, modification time or type.
  Double-click to open a match. Right-click to select it in its containing
  folder, reveal it in the system file manager, or copy its path or name.
  On Windows, drag a result to another application to copy or link it.
  **Save list** writes every matching full path in display order to a text file.
- **Details view** with Name, Date modified, Type and Size columns. Click a
  header to sort; folders stay first. Columns resize, reorder and hide.
- **Selection** like Explorer: click, `Ctrl`+click, `Shift`+click, `Ctrl+A`,
  arrow keys, `Home`/`End`, `Page Up`/`Page Down`.
- **Open** with double-click or `Enter`: folders navigate, files launch in
  their default program (a PDF in Adobe Acrobat or Preview, whichever the
  desktop has as its default). The built-in viewers below are on the
  context menu's "View in Davesplorer", and the **View** menu can make
  double-click use them instead.
- **History**: Back/Forward/Up buttons, `Alt+Left`/`Alt+Right`/`Alt+Up`,
  `Backspace` for back, `F5` to refresh.
- **Live folders** (macOS and Linux): a file or folder another program
  creates, removes, renames or writes shows up in the view within a moment,
  without `F5`. The list keeps its scroll position, selection and the
  folders opened in it. Nothing is watched while the window is minimized;
  the views catch up when it comes back. On Windows `F5` is still the way.
- **Views**: every open location is its own dockable window, titled after
  its folder. New views (`Ctrl+T`, the `+` toolbar button, "Open in new
  view") appear as tabs beside the active view; drag a tab out to dock it
  beside, above or below another, or float it. **View > Split view right /
  down** (`Ctrl+Shift+Right` / `Ctrl+Shift+Down`, or the toolbar buttons)
  opens a second view of the current folder next to it in one step, for a
  dual-pane layout. `Ctrl+Tab` cycles views, `Ctrl+W` closes the active one,
  and closing the last view exits. The layout is remembered.
- **Pinned views**: right-click a view's tab and choose **Pin**. The tab
  shows a pin and the view reopens at the next launch, in the folder it was
  showing and docked where it sat; **Remove pin** on the same menu undoes
  it. Pins are written to `settings.ini` straight away. A pinned folder
  that is missing at startup (an unmounted drive) is skipped but kept, and
  comes back once the folder does. A folder passed on the command line
  replaces the unpinned views only.
- **Saved layouts**: **File > Save layout as...** writes the current
  arrangement to a `.dslayout` file of your choosing: every open folder
  view with its folder, view mode and pin, how the window is split between
  them, which tab each stack shows in front, and where the navigation pane
  sits. **File > Open layout...** and **File > Recent layouts** (the last
  eight) bring one back, replacing the open views, pinned views included,
  with the layout's. **File > Save layout** overwrites the layout last
  opened or saved. Layouts are suggested a `layouts` folder beside
  `settings.ini`; the file dialogs are the desktop's own.
- **File operations**: New folder (`Ctrl+Shift+N`), new text file, Rename
  (`F2`), Delete to Recycle Bin (`Del`), Delete permanently (`Shift+Del`),
  Copy as path. Copy and move go through the Windows shell, so its progress
  and conflict dialogs appear exactly as they do in Explorer.
- **Cut, copy and paste** (`Ctrl+X`/`C`/`V`) use the real Windows clipboard
  (`CF_HDROP` plus the preferred drop effect), so files copied in Explorer
  paste here and files copied here paste in Explorer. Cut items show ghosted
  until pasted; a cut+paste moves and then empties the clipboard.
- **Drag and drop**: drag selected items onto a folder row, the empty part
  of the list, a folder in the navigation pane, another view, or a breadcrumb.
  Same drive moves, another drive copies; `Ctrl` forces copy, `Shift` forces
  move, and the drag tooltip says which. A drag parked over a tab or a closed
  tree node opens it. Files dragged in from Explorer or any other program
  land in the folder under the cursor; dragging out of the window hands the
  items to Windows, so they can be dropped on Explorer, the desktop, or an
  editor.
- **Thumbnails view**: **View > Thumbnails** (or the grid button on the
  toolbar) lays the folder out as a grid, Explorer's icon views. PNG, JPEG,
  BMP, GIF, TGA, PSD, HDR and PNM files show a real thumbnail, decoded on a
  background thread so a folder of big photos never stalls; everything
  else shows its icon large. **View > Thumbnail size** picks Small, Medium,
  Large or Extra large. Selection, rubber-band, drag and drop, context
  menus and keyboard (arrows move across and down the grid) all work as in
  the details table, and the choice is remembered for new views. Names are
  cut to two lines; the tooltip has the whole one.
- **Image viewer**: "View in Davesplorer" on an image opens it in a file view, a
  dockable window on the right of the folder view (drag its tab anywhere
  a folder view can go). The first file view splits the folder view in
  two; later ones join it there as tabs. Wheel zooms about the cursor, dragging pans, double-click
  flips between fit and real pixels, `+`/`-`/`0`/`1` zoom in, out, fit and
  100%, `Left`/`Right` step through the folder's images, `Ctrl+W` closes.
  The toolbar jumps the folder view to the file or opens it with the
  default program. **View > Open images in Davesplorer** makes
  double-click open images here too; the context menu's "View in Davesplorer"
  and "Open with default program" are always there. Very large images are
  shown reduced; animated GIFs show their first frame; EXIF rotation is
  not applied.
- **PDF viewer**: "View in Davesplorer" on a `.pdf` shows every page in one scrolled
  column, rendered by PDFium on a thread of its own (the engine and canvas
  come from [davepdf](https://github.com/evaderkrub/davepdf)). Fit width,
  fit page, zoom (toolbar, `+`/`-`, `Ctrl`+wheel about the pointer),
  rotate (`R`), the page box to jump to a page, the document's outline
  under Contents, and its links: inside the document they jump, web links
  open in the browser. `Ctrl+F` finds, lighting up every match; `Enter`
  and `F3` step through them. Drag across text to select it and `Ctrl+C`
  copies it (the whole page when nothing is selected); drag elsewhere
  pans. A password-protected file asks for its password.
- **Markdown viewer**: a `.md` file is shown rendered, the way a code host
  shows a README: headings, emphasis, inline code, lists and task lists,
  quotes, code blocks with a Copy button, tables with their alignment,
  the file's own pictures (web pictures, such as badges, show as their
  alt text and are never fetched), and raw HTML reduced to what reads as
  text, keeping `<img>` and `<br>`. Links go where they point: a heading
  in the file, another Markdown file (opened in the same view, with Back,
  `Backspace` or the mouse's back button to return), a folder (in the
  folder view), another file, or a web page in the browser. Contents
  lists the headings, `Ctrl+F` finds, Source shows the text itself to
  select and copy, and an edit saved in another program is picked up
  within a second. **View > Open PDF and Markdown in Davesplorer** makes
  double-click open both here instead of in their default programs. `davesplorer file.pdf` (or `.md`) opens the folder
  with the file shown, so Davesplorer can be the desktop's handler for
  either.
- **Text viewer**: source code, scripts, JSON, YAML, logs and the rest
  (`.py`, `.sh`, `.json`, `.cpp`, `.asc`, `.dbc` and about 150 other
  extensions) open as text in the fixed-width face with line numbers. A
  file with no extension (`Makefile`, `LICENSE`, a script) opens the same
  way when it reads as text, and any file that reads as text, whatever
  its extension, can be opened with "View in Davesplorer". UTF-8, UTF-16
  with a byte-order mark and Latin-1 are read; LF, CRLF and CR line ends
  all work. Drag to select (double-click a word, triple-click a line),
  `Ctrl+C` copies, `Ctrl+F` finds, `Ctrl+G` goes to a line. Only the lines
  in view are drawn, so a large log scrolls freely; files over 128 MB show
  their first 128 MB. An edit saved elsewhere shows within a second, and a
  view scrolled to the end stays there, so a growing log can be watched.
  **View > Open text files in Davesplorer** makes double-click open them here.
- **Extract archives** (Linux and macOS): right-click an archive for "Extract here",
  "Extract to "name/"" or "Extract to..." (a folder of your choosing);
  double-click asks which, or opens it with its program, until told what
  to do every time (**View > Double-click on an archive**). ZIP (with a
  passphrase too), 7z, RAR, tar and its .gz/.bz2/.xz/.zst/.lz4 forms, a bare
  .gz/.xz/.zst file, ISO, CAB, CPIO, DEB and RPM are read by libarchive in
  the app; 7-Zip, when installed, takes the rest. An archive holding one
  folder is not nested in a second one. Everything is unpacked into a
  hidden folder first and moved into place at the end, so Cancel, a wrong
  passphrase or a damaged archive leaves nothing half-done; names already
  taken ask Replace (to the trash), Skip or Keep both. Nothing is written
  outside the destination: `..`, absolute paths and paths through links
  are skipped and reported. Edit > Undo sends what was unpacked to the
  trash.
- **Settings menu**: the options that are not about one view, with
  "All settings..." opening a Settings window. **Move archives to
  'zipped-originals' after extracting** puts each archive away in a
  folder of that name beside it once it is unpacked (the name is yours to
  pick; Undo brings the archive back). **Also extract archives found
  inside** goes on into every archive among what was unpacked, each into
  its own folder beside it, up to 8 levels down and 500 archives.
- **Vertical tabs** (Settings menu): each pane lists its tabs down its
  left side instead of in a row on top, with "+" at the bottom for a new
  tab in that pane, the way Directory Opus shows folder tabs. A split
  gives each half its own column. Click to switch, drag a tab onto another
  to reorder, middle-click or right-click to close; the column's width is
  dragged at its edge and remembered. Folder tabs carry the shortcut bar's
  red folder, in larger type than the rest of the interface.
- **Font and text size** (Settings menu, or Appearance in the Settings
  window): Open Sans, which ships with the app, or Ubuntu, Noto Sans,
  DejaVu Sans, Liberation Sans or Fira Code where installed, at 12 to 30
  pixels. This sizes the text only; zoom (Ctrl + mouse wheel) still scales
  everything.
- **Starts where you left off**: the views, their tabs, the splits and
  which tab was in front come back at the next start, from a
  `session.dslayout` written beside the settings whenever the layout
  changes, so a crash or a kill keeps it too. Starting Davesplorer on a
  folder opens that folder instead. Settings > All settings... > Starting
  turns it off. Image and document viewers and Programs windows are left
  out, as they are from saved layouts.
- **Settings are saved as they change**, within half a second and by
  writing a new file and renaming it over the old one, so a crash, a kill
  or a second window closing later keeps them; not only at a clean exit.
- **Context menus** on items and on the empty area, plus "Show in Windows
  Explorer" and "Open terminal here". Each view's status bar also has New
  folder, Open terminal and Open in Windows Explorer buttons at its right
  end.
- **Open git remote**: on the context menu of a folder, a file, or the
  empty area, when the folder is inside a git repository (a worktree or a
  submodule counts). It opens the remote's web page in the default
  browser: one entry for one remote, a submenu naming each for several.
  `git@host:owner/repo.git` and `ssh://` addresses are opened as
  `https://host/owner/repo`, and a user name or token in the URL is
  dropped. A remote that is a local path is listed but greyed out. The
  repository's own files are read, so git need not be installed.
- **Run a program** (Linux): a file the execute bit makes runnable is
  recognised as one -- the application icon and "Application" in the Type
  column where it has no extension -- and the item context menu's "Run"
  starts it, in the folder being shown, with nothing passed through a shell.
  The entry stays greyed out for anything that is not a program.
- **Command line**: `davesplorer.exe <folder>` opens that folder;
  `davesplorer.exe <file>` opens the file's folder with the file selected.
  Explorer's own switches work too (`/select,"path"`, `/e,folder`), so a
  program that runs `explorer.exe /select,...` can run `davesplorer.exe`
  with the same arguments.
- **View options**: hidden items, file name extensions, navigation pane,
  status bar.
- **Scaling**: `Ctrl++` / `Ctrl+-` / `Ctrl+0` or `Ctrl`+wheel zoom the whole
  interface, independently of the monitor's DPI scale, which is also honored.
- **Themes**: Wili Dark (default), Slate Dark, Light, Midnight, Nord. Styles,
  fonts (Open Sans, Fira Code) and Material Design icons come from fwcom.
- **About** box under Help, modal like every dialog here.
- **App icon**: a red folder, embedded as a Windows resource (Explorer, the
  taskbar and the window title bar all show it) along with version info.
  `tools/make_icon.py` redraws `assets/icon/davesplorer.ico` and `.png`
  with Pillow.

Settings (theme, zoom, view options, window size, last folder) persist in
`settings.ini` beside the executable; the dock layout persists in `imgui.ini`
beside it too. Every runtime path is resolved from the executable's own
directory, never the working directory.

## Using it instead of Explorer

`register.ps1` (staged beside the exe, source in `tools/`) wires Davesplorer
into the shell for the current user only; nothing needs administrator
rights and `-Unregister` puts everything back.

    .\register.ps1                          "Open in Davesplorer" on the right-click menu of folders and drives
    .\register.ps1 -Default -WinE           folders open in Davesplorer; Win+E and the taskbar Explorer button start it
    .\register.ps1 -Default -WinE -Interceptor   also catch apps that launch explorer.exe by name
    .\register.ps1 -Unregister              back to Explorer (everything, interceptor included)

Explorer keeps running as the desktop shell (taskbar, Start menu, desktop);
only the "open a folder" paths are redirected. Davesplorer's own "Show in
Windows Explorer" and the status bar's Explorer button call `explorer.exe`
directly, so they still open the real thing. The Win+E redirect uses the
shell's File Explorer object verb, a documented per-user override; if a
Windows update ever stops honoring it, PowerToys Keyboard Manager can map
Win+E to `davesplorer.exe` instead.

The verbs above cover programs that ask the shell to open a folder, but not
programs that run `explorer.exe /select,"file"` by name (a common way to
"reveal" a file); nothing in the registry can redirect a launch by exe name.
`-Interceptor` covers those too, system-wide. It installs `explorer_shim.exe`
(built and staged beside `davesplorer.exe`, source in `src/platform`) as the
Image File Execution Options debugger for `explorer.exe`: Windows then runs
the shim in place of every `explorer.exe` launch. The shim reads the
arguments and diverts only what it recognizes as browsing a folder (a folder
path, or `/select` `/e` `/root` naming one) to Davesplorer; everything else,
above all the argument-less launch that is the desktop shell itself, runs the
real Explorer from a private copy, unchanged. Pass-through is the default, so
an unrecognized launch never goes to Davesplorer and the shell can't be lost.

The interceptor catches launches that name `explorer.exe` and so create a
new process. `-Default` catches "open this folder" requests that resolve the
folder's handler instead: it sets both the folder's default verb (double
click) and its `open` verb command (what apps request with
`ShellExecute("open", folder)`), and blanks the `open` DDE entry so the
folder is not handed to the running desktop Explorer. A program that was
already running when you registered may have cached the old handler:
`register.ps1` broadcasts an association-change notification to refresh
them, but a few only re-read on restart.

This is admin-level and system-wide (it writes HKLM), and it is the same
registry mechanism some malware uses to hijack the shell, so Defender or an
antivirus may flag it. `register.ps1 -Interceptor` re-elevates itself for the
one write. Recovery, should the desktop ever fail to appear: Ctrl+Shift+Esc
for Task Manager, run `powershell`, then `register.ps1 -Unregister`.

The shim has a dry-run mode for inspecting its routing without launching
anything: set `DSP_SHIM_DRYRUN=1` and it appends each decision to
`%TEMP%\dsp_shim.log` instead. For example:

    $env:DSP_SHIM_DRYRUN=1
    & .\explorer_shim.exe "C:\Windows\explorer.exe" "C:\Users"          # -> DAVESPLORER
    & .\explorer_shim.exe "C:\Windows\explorer.exe" shell:MyComputerFolder  # -> EXPLORER
    & .\explorer_shim.exe "C:\Windows\explorer.exe"                     # -> EXPLORER (the shell)
    Get-Content $env:TEMP\dsp_shim.log

## Layout

    CMakeLists.txt
    CMakePresets.json     release / debug presets, build dirs under C:/buildfiles/davesplorer
    build.cmd             finds Visual Studio, then configure + build + test
    src/main.cpp          entry point, nothing else
    src/app/              application state and logic, no ImGui
    src/ui/               everything that draws
    src/platform/         Win32 platform layer and shared SDL host loop
    src/platform/linux/   Linux filesystem, clipboard, and desktop integration
    src/platform/macos/   macOS equivalents, in Objective-C++
    assets/fonts/         Open Sans, Fira Code, Material Icons
    assets/icon/          the red-folder app icon (.ico, .png)
    tools/make_icon.py    regenerates the icon
    tests/                console test binaries
    cmake/dsp_imconfig.h  ImGui configuration (test-engine hooks on)
    cmake/Info.plist.in   macOS bundle keys

The interface reads application state and owns none of it. `app::AppState`
and `app::Tab` are plain structs; the unit tests exercise navigation,
listing, sorting, selection and file operations without a window. Failures
cross module boundaries as `bool` plus an error string, never as exceptions.

## macOS

Requires the Xcode command line tools (`xcode-select --install`) plus CMake
3.24+, Ninja and libarchive; with Homebrew, `brew install cmake ninja libarchive`.
The rest of the platform layer is Objective-C++ against Foundation, AppKit and
UniformTypeIdentifiers, which ship with the system. The first configure
downloads SDL3, Dear ImGui, and the test engine. `brew install sevenzip` is
optional: with it, archives libarchive cannot open extract too. The app links
Homebrew's libarchive, so it runs on Macs that have it installed.

```sh
./build.sh                         # configure, build, and run both test suites
open ./build/macos-release/stage/davesplorer.app
./build/macos-release/stage/davesplorer.app/Contents/MacOS/davesplorer "$HOME/Downloads"
./build.sh debug                   # optional debug build
```

`build.sh` picks the preset from `uname`; the manual commands are
`cmake --preset macos-release`, `cmake --build --preset macos-release`, and
`ctest --preset macos-release --output-on-failure`. SDL renders through
Metal.

The build produces a real `davesplorer.app`: without a bundle, macOS has no
icon, name or identity to read for the app and shows it in the Dock
borrowing the icon of whatever launched it. `Contents/Resources` holds the
icon and the assets, and `platform::ExecutableDir` resolves there inside a
bundle, so assets load the same way as on the other platforms. The `.icns`
is generated at build time from the same 256px PNG the other platforms use,
by `sips` and `iconutil`; 256px is that PNG's ceiling, which covers the Dock
at Retina but leaves Finder's largest preview soft. The bundle declares no
document types, so Finder does not offer Davesplorer as a handler for
folders; pass a path on the command line instead. Settings and the dock
layout live in `~/Library/Application Support/davesplorer`. Home and special folders come
from the standard search paths, with Movies in place of Videos. “This PC”
shows the root volume and everything mounted under `/Volumes`, named the way
Finder names it. Items are hidden by a leading dot or by the filesystem’s
own hidden flag. Type names come from UniformTypeIdentifiers.

Delete moves to the Finder trash through `NSFileManager`; permanent deletion
requires the existing confirmation dialog. Rename and move are atomic and
never overwrite (`renamex_np` with `RENAME_EXCL`). “Open” and “Reveal” hand
off to `NSWorkspace`, and “Open terminal here” launches Terminal.app.

The default APFS volume folds case, so two names differing only in case are
one item; the tests detect this rather than assume it.

Cut/copy/paste goes through `NSPasteboard` rather than SDL, which on macOS
would publish a custom type as a synthesized `dyn.` identifier no other
application knows and would read back only the first pasteboard item. Files
copied here paste in Finder and files copied in Finder paste here, all of
them. Each file is written as a `public.file-url` item; the paths also ride
along verbatim in a private type, because a file URL comes back canonically
decomposed and this app’s own paste wants the bytes it was given. Cut is
private too — nothing on macOS cuts files through the pasteboard, so other
applications see a plain copy. Off the Cocoa driver, which is how the tests
run, the clipboard is a private pasteboard, so a test run leaves whatever
you have copied alone.
**Dragging out to another application is not implemented on macOS yet; use
copy/paste instead.**

## Windows build

Requirements: Visual Studio 2022 or later with the C++ workload, CMake 3.24+,
Ninja, and network access on the first configure (SDL3, Dear ImGui and the
ImGui Test Engine are fetched with FetchContent and linked statically, as is
the C runtime).

    build.cmd                 release: configure, build, run tests
    build.cmd debug           same for the debug preset
    build.cmd release build   just build

Output:

    C:\buildfiles\davesplorer\release\stage\     davesplorer.exe + assets\   (copy this folder)
    C:\buildfiles\davesplorer\release\tests\     davesplorer_unit_tests.exe, davesplorer_e2e_tests.exe

Project code compiles with `/W4 /WX /permissive-`.

## Tests

- `davesplorer_unit_tests` covers path handling, number formatting, settings
  and layout-file round-trips, pinned views at startup, git remote lookup
  and URL mapping, navigation history, listing/sort/filter, selection rules and
  file operations against a scratch folder under `%TEMP%`.
- `davesplorer_e2e_tests` runs the real interface headless under the Dear
  ImGui Test Engine: it types into the address bar, double-clicks folders,
  uses Back/Forward/Up and the breadcrumbs, filters with the search box,
  selects with Ctrl/Shift, sorts by column header, opens the About modal,
  zooms, switches themes, opens, cycles and closes views, splits a view and
  drags a file from one side to the other, creates, renames, deletes and
  cut/copy-pastes files through the dialogs and shortcuts, drags rows onto
  folders, breadcrumbs and the navigation tree, simulates a drop arriving
  from another program, pins a view from its tab's menu, saves a split
  layout and opens it again from the recent list, and offers a fake
  repository's remotes on the context menu.
  `davesplorer_e2e_tests <name-filter> -v` runs one test with a debug log.

The unit tests exercise the real Windows clipboard and put any text that
was on it back afterwards.

Both are registered with CTest; `build.cmd release test` runs them.

## License

Davesplorer is released under the MIT License (see `LICENSE`). Bundled
third-party assets keep their own licenses, each beside the files in
`assets/fonts`: Open Sans and Fira Code under the SIL Open Font License 1.1,
Material Icons under the Apache License 2.0. SDL3, Dear ImGui and the ImGui
Test Engine are fetched at build time under their respective zlib and MIT
licenses, as is md4c (MIT). PDFium is fetched as the prebuilt shared
library from the pdfium-binaries project and staged beside the executable;
its license (BSD-3-Clause, with those of the libraries it bundles) is
staged as `assets/licenses/PDFium.txt`, and md4c's beside it.
