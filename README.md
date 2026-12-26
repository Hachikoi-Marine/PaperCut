# Paper Cut

Simple video editing for Windows and Linux. Cut, copy, paste, done. Written in [Blood](https://blood-lang.org).

- One video track and as many audio tracks as you like. A new edit starts with one of each.
- Split, cut, copy, paste, trim and move clips, or mark a section and cut it out of every track at once.
- Drop files on the window or click Import. Brings in most video, sound and picture files. Each one is converted once into a copy that is quick to edit; your own files are never changed.
- Three transitions: fade, through black and wipe.
- Separate the audio from a video and edit it on its own.
- Exports MP4, or only the sound as MP3 or WAV.

## Install

Get the newest version from [Releases](https://github.com/Hachikoi-Marine/PaperCut/releases/latest).

**Windows 10 and 11:** run `PaperCut-Setup.exe` and click **Install**. Windows may warn about an unknown publisher, because the program isn't signed. If the ransomware protection of Windows is on, the installer asks whether Paper Cut may save files anywhere; Windows then asks you to confirm. That adds only `PaperCut.exe` to its allowed apps, and you can undo it in Windows Security, under Ransomware protection. Remove it from Windows Settings, under Installed apps. To use it without installing, run it with `--portable`.

**Linux (x86_64):** make `PaperCut-x86_64.AppImage` executable and open it. It needs a desktop with X11 or Wayland and Vulkan. Without FUSE, start it with `--appimage-extract-and-run`.

**Updates:** the button at the bottom right finds, downloads and installs a new version, on both systems. On Linux it replaces the AppImage where it is, and needs `curl`, `wget` or Python for the download.

FFmpeg is included, so there is nothing else to install.

## Shortcuts

| Key | What it does |
|---|---|
| Space | play or pause |
| S | split at the playhead |
| Ctrl X, C, V | cut, copy, paste |
| Delete | delete the clip or section |
| Shift + drag, or I and O | mark a section on all tracks |
| A | separate the audio from a video |
| M | mute the clip |
| Left, Right | one frame back or forward (with Shift: ten) |
| Ctrl + wheel, F | zoom the timeline, show all of it |
| Ctrl Z, Y | undo, redo |

Converted copies take disk space, often more than the original file. **Clean up** removes the ones the open edit doesn't use.

## Without a window

`PaperCut --render edit.papercut out.mp4` exports a saved project. The exit code is 0 when it worked.

## Build

**Windows:** `pwsh -File build.ps1` checks, tests and builds. It needs Blood 0.0.22, LLVM and the Visual Studio C++ tools, and downloads FFmpeg the first time. `tools/install-test.ps1 -Exe PaperCut-Setup.exe -Out <new folder>` installs, updates and removes it for real, in a folder of its own.

**Linux:** see [.github/workflows/linux.yml](.github/workflows/linux.yml), which builds the AppImage and tries it.

| File | What it does |
|---|---|
| `app/edit.blood` | the timeline: every edit, without files or windows |
| `app/project.blood` | projects, and what FFmpeg is asked to do |
| `app/work.blood` | importing, exporting and saving |
| `app/release.blood` | finding and downloading updates |
| `app/window.blood`, `app/timeline.blood` | the window |
| `app/media.c` | preview pictures and mixing sound |
| `app/host_win.c`, `linux/app/host_linux.c` | what each system does its own way |
| `pkg/` | Blood's own UI library, v0.0.22 (MIT), with small changes: `pkg/ui/win/shell_win.c` shows the icon, and `pkg/ui/linux` accepts dropped files |

## Third-party parts

See [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
