# Dio File Manager

A fast, light and smooth file manager for Windows, written in C and modelled on GNOME Files (Nautilus).
It is a single executable of under 800 KB.

![A 54-second film of Dio File Manager: Win+E default switch, continuous zoom from icons to list with folder sizes, What Grew drive chips, Disk Tree treemap, Just Made grouped files with Undo, Blink Compare for two pictures, search from either English or Persian keyboard, and optional local-CLI AI tools for naming, explaining and checking files](docs/media/film.webp)

[Watch the film with sound (MP4)](docs/media/film.mp4)

![The main window in the dark theme, in grid view: a sidebar with the drives and their fill bars, and a folder of files](docs/media/grid-dark.png)

## What it looks like

![Opening the view menu and dragging the zoom slider: the grid grows to large icons, shrinks to the list with the size of each folder, and grows back to a medium grid](docs/media/zoom.webp)

The view menu's zoom slider moves from large icons to the list view and back in one continuous drag.

![Dragging the window's corner: the grid reflows while the window narrows, the sidebar slides away, and it slides back when the window grows again](docs/media/resize.webp)

Making the window narrower reflows the grid as you drag; the sidebar slides away when there is no room for it and back when there is.

![Dragging a box over three files, cutting them, opening a folder, pasting, and going back](docs/media/everyday.webp)

Everyday work: a box selects three files, Ctrl+X and Ctrl+V move them into another folder, and Back returns.

![Typing "report" in the search field, then choosing Open File Location on a shortcut in the results](docs/media/search.webp)

Search looks in the folder and everything below it. Open File Location on a shortcut jumps to the file it points to.

![The list view with the size of every folder](docs/media/list-sizes-dark.png)

The list view shows the size of each folder, measured in the background.

![The right-click menu of a shortcut, with Open File Location](docs/media/shortcut-menu-dark.png)

A right-click menu on a shortcut; Open File Location jumps to the file it points to.

![The sidebar's Remove from Sidebar menu, with two folders added to the sidebar](docs/media/sidebar-menu-dark.png)

Any folder can be added to the sidebar and removed from it again with a right click.

![A folder of pictures with thumbnails](docs/media/photos-dark.png)

Picture thumbnails.

**Light theme.** The window follows the Windows light or dark setting. The same views in the light theme:

![The main window in the light theme, in grid view](docs/media/grid-light.png)

![The list view in the light theme, with the size of every folder](docs/media/list-sizes-light.png)

![A folder of pictures with thumbnails in the light theme](docs/media/photos-light.png)

## What it does

- Grid view with four icon sizes and a list view (Name, Size, Modified, Type), joined by one continuous zoom slider.
- Folder sizes in the list view, measured on background threads so the window never waits.
- A disk tree (Ctrl+3, or the third toggle in the view menu): the open folder as a treemap, where each file or folder is a rectangle as big as its share, with the biggest folders opened one level down. Use it to see what fills a drive.
- A sidebar with Recent, Just Made, Starred, Trash, your folders and your drives, each drive with a bar showing how full it is. Add or remove any row. Removable drives have an Eject button.
- Drive growth chips ("What grew"): fixed drives that grew by at least 100 MB show a `+GB` chip and a lighter segment on the bar; clicking it lists which folders grew over the past week.
- Just Made: tracks files created on your fixed drives over the last 24 hours, grouped by folder with file count and total size, with one-key Move to Trash and Undo.
- Copy, move, rename, new folder and Move to Trash with Undo, on worker threads, with a progress ring and a dialog for name conflicts (Replace, Keep Both, Skip).
- Compare two pictures: select two images and choose Compare Pictures to wipe between A and B with a split handle, hold Space to flip, or blink every half second.
- Drag files out to other programs and drop files in.
- Select with a box, with Ctrl and click, or with the keyboard.
- Search inside a folder and everything below it; queries still match when typed on the wrong keyboard layout between English and Persian.
- Optional AI menu using a coding agent you already have installed (Claude Code, Codex, Gemini CLI or Ollama; stays dormant until used, asks for no key, read-only): Suggest names (Ctrl+Shift+R, preview short names and press Tab to accept, plus F2 suggestions on camera or generated names), What is this (one-popover explanation of a file or folder), and Why is this here? (`?`, checks what made an item and whether it is safe to trash).
- Open With, Open in Terminal, Properties, Copy Path, and Open File Location for shortcuts.
- The folder you are looking at updates by itself when files are added, renamed or removed.
- Picture thumbnails, and file and folder names in any language.
- Back and forward with Alt+Left and Alt+Right or the mouse buttons, and a path bar you can type in (Ctrl+L).
- Optional: use it as the program Windows opens folders with, Win+E included. It can be switched off again and restores the previous setting exactly.

## Install and start

For Windows (x64), tested on Windows 11 and not yet on Windows 10. There are four ways.

**With your coding agent.** Paste this into Claude Code, Codex or another coding agent. It takes under a minute:

```text
Install Dio File Manager on this Windows PC and make it my default file manager. In PowerShell, run:

irm https://github.com/omid3098/dio-file-manager/releases/latest/download/install.ps1 | iex

Then tell me to press Win+E.
```

**Yourself, in PowerShell.** Run the same line. It installs or updates the app for your user only, adds it to the Start menu and makes it the program Windows opens folders with, Win+E included. [install.ps1](install.ps1) is the script it runs. To give folders back to Explorer, run `dio-file-manager.exe --default-fm off` from `%LOCALAPPDATA%\Programs\Dio File Manager`.

**By hand.** Download `dio-file-manager.exe` from the [latest release](https://github.com/omid3098/dio-file-manager/releases/latest), put it in a folder of your own and run it. The file is not signed, so Windows may warn you the first time.

**From source.** You need:

- Visual Studio 2022 or its Build Tools, with the "Desktop development with C++" workload (the MSVC compiler)
- CMake 3.14 or newer
- Git, and an internet connection for the first build: it downloads the UI library the app is built on, [CUI](https://github.com/yappologistic/CUI) (MIT licence), at a fixed commit

Build, from a PowerShell window in the repository folder:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config MinSizeRel --target dio-file-manager -j 8
```

The build fails if the executable grows past 800 KB. You can already run it from `build\MinSizeRel\dio-file-manager.exe`.

To install it for your Windows user (no administrator rights needed), copy it to a folder of your own and add a Start menu entry:

```powershell
$install = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
New-Item -ItemType Directory -Force $install | Out-Null
$exe = Join-Path $install 'dio-file-manager.exe'
Copy-Item -LiteralPath 'build\MinSizeRel\dio-file-manager.exe' -Destination $exe -Force
$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut((Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\Dio File Manager.lnk'))
$shortcut.TargetPath = $exe
$shortcut.WorkingDirectory = $install
$shortcut.IconLocation = "$exe,0"
$shortcut.Save()
```

Then open **Dio File Manager** from the Start menu. It opens your Home folder in grid view.

To update while a window is open, rename the running `dio-file-manager.exe` to `dio-file-manager.old.exe`, then copy the new one to the normal path.

### Command line

- `--path DIR` starts in a folder.
- `--view grid` or `--view list` picks the view; `--theme light` or `--theme dark` picks the theme.
- `--shot OUT.png` draws the window into a picture file without showing it. It also takes `--size WxH` and `--select NAME`.
- `--default-fm on` makes it the program Windows opens folders with, Win+E included; `--default-fm off` gives that back to Explorer, and `--default-fm status` exits with 0 while it is on.

## Development

The code is in `src/`. The window is built with CUI; the file work (copying, trashing, searching, folder sizes) lives in separate modules that never call the UI library.

`tests/` holds console tests, which build with the app and run with CTest (`ctest --test-dir build -C MinSizeRel`), and real-input checks that drive the window with Win32 mouse and keyboard messages on a hidden desktop. Those checks use helper tools that are not in this repository, so for now they only run on the author's machine. They keep their files under `.agent-work/`, which git ignores.

Releases are automatic. A push to `main` that changes `src/`, `CMakeLists.txt`, `cmake/` or `install.ps1` builds the app, runs the console tests, and, when they pass, publishes the next patch version (`v0.1.3` after `v0.1.2`) as a GitHub release with `dio-file-manager.exe` and `install.ps1` attached. The install line above always takes the newest release. A push that only touches docs, the README, the film source, tests or `.github/` releases nothing. The workflow is `.github/workflows/release.yml`; it can also rebuild an existing tag by hand.

## License

MIT. See [LICENSE](LICENSE).
