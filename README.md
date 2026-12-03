# Dio File Manager

A fast, light and smooth file manager for Windows, written in C and modelled on GNOME Files (Nautilus).
It is a single executable of under 800 KB.

![A 54-second film of Dio File Manager: Win+E default switch, continuous zoom from icons to list with folder sizes, What Grew drive chips, Disk Tree treemap, Just Made grouped files with Undo, Blink Compare for two pictures, search from either English or Persian keyboard, and optional local-CLI AI tools for naming, explaining and checking files](docs/media/film.webp)

[Watch the film with sound (MP4)](docs/media/film.mp4)

## Screenshots

![The main window in the dark theme, in grid view: a sidebar with the drives and their fill bars, and a folder of files](docs/media/grid-dark.png)

![The list view with the size of every folder](docs/media/list-sizes-dark.png)

The list view shows the size of each folder, measured in the background.

![The main window in the light theme, in grid view](docs/media/grid-light.png)

The window follows the Windows light or dark setting.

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

For Windows (x64), tested on Windows 11 and not yet on Windows 10. There are three ways.

**With your coding agent.** Paste this into Claude Code, Codex or another coding agent. It takes under a minute:

```text
Install and open Dio File Manager on this Windows PC. Download install.ps1 from the latest release
(https://github.com/mehmet2030/dio-file-manager/releases/latest/download/install.ps1) and run the local copy in PowerShell.
```

**Yourself, in PowerShell.** Download `install.ps1` from the [latest release](https://github.com/mehmet2030/dio-file-manager/releases/latest), then run the local copy. It installs or updates the app for your user, adds it to the Start menu and opens it. Updates keep your current default file manager setting. [install.ps1](install.ps1) is the script it runs. It verifies the downloaded executable against the release's `SHA256SUMS.txt` before installing it, and it never runs itself from the internet.

**By hand.** Download `dio-file-manager.exe` from the [latest release](https://github.com/mehmet2030/dio-file-manager/releases/latest), put it in a folder of your own and run it. Windows may warn you the first time you open an unsigned release.

**From source.** You need:

- Visual Studio 2022 or its Build Tools, with the "Desktop development with C++" workload (the MSVC compiler)
- CMake 3.14 or newer
- Git. The UI library the app is built on, [CUI](https://github.com/yappologistic/CUI) (MIT licence), is vendored in `third_party/cui` at a fixed commit, so the build downloads nothing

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

### Default file manager

Open the main menu (≡) and choose **Use as Default File Manager**. Folders open in Dio right away. Sign out and back in for Win+E.

To opt in during installation, pass `-Default` when you run a local copy of `install.ps1`. For the one-line installer, set `$env:DFM_INSTALL_DEFAULT = '1'` first.

To turn it off, clear the same option. For a PowerShell installation you can also run this command. If you installed by hand, use the path to your copy.

```powershell
& "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm off
```

If Win+E still fails after an interrupted setup, turn off Default File Manager, then run the same command with `reset-wine` in place of `off`. Sign out and back in so Explorer reads the change. If Dio still holds Win+E, sign out and back in before retrying the command.

### Uninstall

1. Turn off **Use as Default File Manager**. If turning it off reports an error, run the `--default-fm off` command above before removing the app.
2. Close Dio File Manager. If you manually replaced the executable just before turning off the default, sign out and back in so that executable can finish cleanup. Delete the installed folder `%LOCALAPPDATA%\Programs\Dio File Manager` and the **Dio File Manager** shortcut in your Start menu's Programs folder (`shell:Programs`). For a manual install, delete the executable from the folder you chose.
3. If Dio still handles Win+E, it opens Explorer until Explorer restarts. If you sign out first, cleanup runs at your next sign-in.
4. To remove your saved settings and history too, delete `%APPDATA%\dio-file-manager`.

### Command line

- `--path DIR` starts in a folder.
- `--view grid` or `--view list` picks the view; `--theme light` or `--theme dark` picks the theme.
- `--shot OUT.png` draws the window into a picture file without showing it. It also takes `--size WxH` and `--select NAME`.
- `--default-fm on` makes Dio the default file manager, including Win+E. `--default-fm off` restores the previous settings. `--default-fm status` exits with 0 while it is on.
- `--default-fm reset-wine` removes E from Windows' disabled hotkeys after Default File Manager is off and Dio has released Win+E. Sign out and back in for the change to take effect.

## Development

The code is in `src/`. The window is built with CUI; the file work (copying, trashing, searching, folder sizes) lives in separate modules that never call the UI library.

`tests/` holds console tests, which build with the app and run with CTest (`ctest --test-dir build -C MinSizeRel`), and real-input checks that drive the window with Win32 mouse and keyboard messages on a hidden desktop. Those checks use helper tools that are not in this repository, so for now they only run on the author's machine. They keep their files under `.agent-work/`, which git ignores.

Releases are automatic. A push to `main` that changes `src/`, `CMakeLists.txt`, `cmake/`, `third_party/cui/` or `install.ps1` builds the app, runs the console tests, and, when they pass, publishes the next patch version (`v0.1.3` after `v0.1.2`) as a GitHub release with `dio-file-manager.exe`, `dio-file-manager.pdb`, `install.ps1` and `SHA256SUMS.txt` attached. install.ps1 always takes the newest release. A push that only touches docs, the README, the film source, tests or `.github/` releases nothing. The workflow is `.github/workflows/release.yml`; it can also rebuild an existing tag by hand.

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/). SignPath Foundation enrollment is currently in progress; until signing is active in the release workflow, published releases remain unsigned.

Omid Saadat (@omid3098) is the committer, reviewer and approver. GitHub Actions builds official release binaries from this repository using the [release workflow](.github/workflows/release.yml). Omid approves each build before signing.

Dio File Manager does not collect telemetry, analytics or personal data. The app itself never connects to the network. Only install.ps1 downloads the executable and `SHA256SUMS.txt` from GitHub Releases when you run it. If you explicitly invoke an optional local AI assistant, that assistant may connect to its provider under its own privacy terms. See the data policies for [Claude Code](https://code.claude.com/docs/en/data-usage), [Codex](https://openai.com/policies/privacy-policy/), [Gemini CLI](https://geminicli.com/docs/resources/tos-privacy/) and [Ollama](https://ollama.com/privacy).

## License

MIT. See [LICENSE](LICENSE).
