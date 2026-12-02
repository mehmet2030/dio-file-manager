# Architecture

## Automatic updates

`update.c` is independent of CUI. One below-normal-priority worker sleeps on stop/wake events,
checks after eight seconds and then every 24 hours, and posts WM_APP+21 for state changes.
Launchers, resident/default-manager commands, screenshots and ordinary test-state runs do not check.
Untagged development builds suppress automatic checks and explain an unknown version only on a manual check.
A staged ready update defers background checks. Cancellation closes the published WinHTTP request immediately;
each new check or download clears only its own cancellation event. Production accepts only HTTPS on port 443 from api.github.com,
github.com, objects.githubusercontent.com and release-assets.githubusercontent.com, with normal certificate validation.
WinHTTP automatic proxy selection, TLS 1.2+, explicit timeouts, disabled automatic redirects and at most five
manually validated hops apply to both metadata and assets. Responses are bounded to 64 KB for metadata and 4 MB for assets.

The structural JSON parser binds the exact asset name, size and sha256 digest to one object,
rejecting duplicate required fields, duplicate matching assets, drafts and prereleases. Required tags are strict
vMAJOR.MINOR.PATCH; local +hex and +hex* identities compare by their numeric release version.
Other asset sizes and digests do not constrain the executable asset. Metadata alone sends GitHub's JSON Accept header.
The worker verifies exact length, BCrypt SHA-256 and bounded AMD64 PE32+ executable GUI headers (DLLs are rejected) before flushing staging bytes.
State (`last_attempt`, `retry_after`, `skipped`, `notified`) is read with Win32 file I/O and replaced atomically in APPDATA/dio-file-manager/update.txt.
A path-hashed state mutex serializes read/merge/write, merging only changed fields so another window's skip survives.
Wake commands use a bitmask so notification bookkeeping cannot replace consent commands.
403/429 responses back off for 24 hours. No ETag or unauthenticated redirect-only fallback exists.

Each GUI holds a shared installation lease. Restart takes the path-hashed Local\DioFmUpdate mutex and an exclusive lease;
new windows wait at the same gate. `act_safe_to_restart` covers file jobs, undo, Recent removal, conflict/delete dialogs,
view dialogs, drag/drop and the Ghost rename worker, while excluding the completion ring's fade.
A persistent installing dialog and the action/drop guards prevent new work during the swap.
`defaultfm_quiesce` joins the launcher refresh before applying. Launcher and resident paths wait up to twelve seconds
on the swap gate, then hold it across recovery, testing the app path and CreateProcess. They never disable registration while the gate is busy.

The old GUI supervises the swap on its worker: self becomes .old-PID.exe, verified staging becomes self,
and an explicitly named successor starts with --update-ready and the current folder/place.
The successor waits for a usable frame, signals a named readiness event and waits for commit before launcher sync.
The old process waits at most ten seconds for readiness or early process exit. Failure terminates the quarantined
successor, restores the old bytes and leaves the original GUI open. Success commits, releases the gate and closes the old GUI.
Stale .old-PID.exe and .download.PID files are cleaned only when their owning process has ended.
While holding the swap gate, an opener finding self missing restores the newest valid adjacent backup.
The updater and PowerShell use `.old-PID.exe` backups that shipped launchers can recover after the owner
exits. A repeated PowerShell update can use an unused numeric ID under the swap lock. Recovery also accepts
the earlier dotted names and checks the PE headers and section bounds before restoring an image.
PowerShell restores an interrupted swap even if the new download fails and rolls back if the new process exits
with a failure code during startup.
Rollback retries transient file locks five times and removes failed staging after restoration.

`DFM_LOCAL_UPDATE_FEED` is a compile-time, loopback-only bootstrap option, with update-local.txt storage.
Shipping builds ignore runtime feed overrides except `DFM_TEST_UPDATE_FEED` together with --test-state.
The update smoke additionally uses the test-state-only DFM_TEST_UPDATE_CRASH hook.
MinSizeRel keeps /GL + /LTCG, /Gw, /Oi, /OPT:REF and /OPT:ICF=5. The app uses /Ob2;
CUI keeps its default /Ob1. /Zi and /DEBUG:FULL produce a release PDB without changing the executable size cap.
`ui_update.c` owns consent, toast, footer, narrow indicator and dialog; the core never calls CUI or writes the real
installation in a test. The first-update preview must serve a separately built production target.

One Windows executable in C, built with CMake and MSVC 2022 (Build Tools), CUI fetched with
FetchContent at the commit `cmake/cui-pin.cmake` pins. All text is UTF-8 inside the app; convert to UTF-16 only at Win32 calls.

CUI comes from `omid3098/CUI-yappologistic`, branch `dfm-rtl-input`: upstream (`yappologistic/CUI`) plus its pull request #12, which makes
text boxes join and edit Persian right to left. Without it Persian typed into the text boxes draws unjoined and left to right.
**Move CUI only with `python tools/update_cui.py <upstream-commit>`.** It rebases the branch onto that commit, checks the fix is still in,
pushes the branch to the fork, writes `cmake/cui-pin.cmake` and makes the merge queue's tree `.agent-work/cui-src-<7 characters>`.
Never edit the pin by hand or point it at upstream. Two guards fail the build or the merge queue's full suite if the fix is lost:
CMake stops at configure time when CUI lacks `cui__paint_edit_shaped`, and `tests/use/persian_input_smoke.py` types Persian into the real app.
When #12 is merged upstream, pin an upstream commit that contains it and drop the fork.

CUI_DEFAULT_FONTS=OFF avoids embedding unused Inter/Geist text fonts. `theme_load_fonts` loads text roles
from Windows (Segoe UI and Vazirmatn, falling back to Segoe UI). The app compiles the pinned CUI font-data/inflate
sources, inflates only the existing Lucide asset, loads it with copy=true and frees the decode buffer.
/Gw and /OPT:REF discard the unused text arrays. The cached CUI source and icon glyphs are unchanged.

## Menu dispatch and crash diagnostics

`shellmenu.c` dispatches `--shell-menu` before updater leases, crash handlers or GUI startup. The UI queues
UTF-16 path snapshots to one sleeping client worker. It lazily starts a disposable STA process with an inherited
pipe-handle allowlist, CREATE_NO_WINDOW and System32 working directory. Both request queues have a 16-frame cap;
frames are limited to 1 MiB, 128 rows/paths, 512 submenu tokens and 32x32 icon pixels. The helper validates every
terminated path before calling shell APIs; the client validates result strings, IDs, icon dimensions and frame lengths.
Replies must match helper, session and submenu token; closed or navigated sessions are discarded.
The navigation-generation guard closes only the content menu; sidebar row menus keep their own scope.

Item selections use IShellFolder::GetUIObjectOf; folder backgrounds use CreateViewObject. IContextMenu3/2 receives
WM_INITMENUPOPUP only for requested children, with a bounded 120 ms STA pump and one immediate retry if empty.
The view permits one later empty/placeholder refresh. Root canonical leaf verbs remove commands Dio already owns;
equal-caption GUID/empty-verb pairs are deduplicated conservatively. Owner-drawn items without a caption are omitted.
GDI PARGB icons are converted once to straight RGBA for CUI; the UI owns and destroys the menu textures.

Enumeration times out after three seconds and may terminate its disposable process. INVOKE detaches before writing,
never reads or retries an acknowledgement, and preserves original command offsets, modifiers and the screen point.
There is no kill-on-close job. The hidden ordinary top-level owner pumps its STA until no external thread/process
shell references or owned dialogs remain, including dialogs created on other threads. Registration references are
kept in an explicit baseline; EOF and the 30-second idle timer may exit only after those external owners release.
Shutdown drains already queued actions before closing pipes. A subsequent menu uses a fresh helper after invocation.
Unstarted expansions are coalesced to the latest hover and discarded before Invoke or Close, retaining action order.

`ui_ctxmenu.c` adapts Halo rows for AI and shell menus, reusing one popup and scroll state per depth (five children).
Row IDs hash menu/shell session, depth, row index and original command, never captions. Keyboard input belongs to
the deepest open popup. A new overlapping child ignores a stationary parent pointer until it moves. Geometry,
clipped row rectangles, labels and IDs are included in test-state snapshots. Shell fixtures require --test-state.
Shell row painting shares an icon gutter within each result only when that result contains an icon.
Children inherit the parent's cascade direction until an edge forces a flip. Leaf hover schedules its own dwell/grace
wakeup, so a stationary pointer closes the child. Named disabled shell commands retain their labels.
The helper's hidden Windows IME window does not count as an extension dialog when deciding when to exit.

`ui_actions.c` records a `ctx_act` while building context menus and dispatches it after `ctxmenu_end`.
`ui_views.c` receives the latched item/background status for Trash. Sidebar, path submenu and Main Menu
commands similarly run after closing their menu scopes; updater dialog scopes always close before returning.
Selection helpers recount immediately, path/id snapshots allocate from actual selected items, rename checks
for a missing item, and multi-file Open snapshots paths before shell calls can pump messages.

`crash.c` is independent of CUI. Healthy GUI startup caches image/OS/version/PDB identity, destination paths and
a fixed system-DLL allowlist, arms SEH/CRT handlers and reserves stack space (also on app workers).
The numeric-only 64-entry breadcrumb ring records cold action boundaries and an abstract UI snapshot;
its API accepts no text, paths or pointers. The exception filter uses a bounded static buffer and Win32 I/O,
writes core evidence before a guarded x64 unwind, and never allocates or calls UI, network or symbol services.
Reports contain exception/access type, module-relative offsets, identity and numeric state, never filenames,
search/clipboard text, usernames, registers, raw memory or arbitrary module names. Writes replace
`%APPDATA%/dio-file-manager/last-crash.txt` atomically, with a direct-write fallback. Capture is best effort.

`ui_crash.c` atomically claims that file as `last-crash-view.<pid>.txt` without replacement, validates the
bounded ASCII schema and keeps a sanitized copy in RAM. A second live window cannot delete the first claim;
healthy startup removes only dead-owner claims. Malformed reports are rejected. Screenshot and pre-commit
update-successor windows do not claim reports; a successor arms recovery after its parent commits the update.
`ui_crash_notice` gates the update offer before either `offered` or `update_notified` changes.
Crash triggers (`DFM_TEST_CRASH=ui|worker|startup`) require `--test-state`; ordinary launches ignore them.

The release workflow attaches `dio-file-manager.pdb` beside the executable. /PDBALTPATH embeds only that basename
in the executable's RSDS record, with no build path. Keep the PDB for the exact release that produced the report.
On Windows, resolve a saved report offline with:

```powershell
python tools/symbolize.py last-crash.txt dio-file-manager.pdb
```

The tool checks PDB GUID/Age first, refuses mismatched symbols and uses local DbgHelp without a symbol server.
It prints each resolvable module offset as a function and numeric source file:line; unknown frames stay unresolved.

## Files and owners

| Files | What |
|---|---|
| `CMakeLists.txt` | Build. Compiles every `src/*.c` (a glob), links CUI and `shell32 ole32 oleaut32 uuid shlwapi propsys comctl32 dwmapi setupapi cfgmgr32`, adds `tests/` when it exists, and fails a Release or MinSizeRel build whose exe is over the size budget (`docs/design.md`). |
| `src/main.c`, `src/ui_*.c`, `src/theme.c` | The window: header rows, sidebar, grid and list views, menus, popovers, toasts. |
| `src/ui_sizes.c` | The window's side of folder sizes: asks the engine for the shown listing's child folders once per listing, gives the Size cell its text or "…" (`sizes_cell`), copies known sizes into the entries before a size sort (`sizes_fill`), totals the selection for the status pill, and does the one re-sort when every shown folder is in (`app_resort_keep`, which keeps the selection and the first visible row). The engine's callback posts `WM_APP+7` (`WM_DFM_SIZES`) so the window wakes and redraws. |
| `src/ui_dnd.c` | Drag and drop with OLE. `OleInitialize` runs once in `main.c` (the window opts out of `DragAcceptFiles` and calls `RegisterDragDrop`). Out: a custom `IDataObject` (CF_HDROP and Preferred DropEffect, built by `clip_make_hdrop` and `clip_make_effect` in `clip.c`), an `IDropSource` and the drag image (`IDragSourceHelper`). A press on an icon or name calls `dnd_press` (`ui_grid.c`, `ui_list.c`); `dnd_frame_end` at the end of the frame starts the drag past `SM_CXDRAG` and posts `WM_DFM_DRAG`, so `DoDragDrop` (its own modal loop) runs from the window hook, never inside a frame. In: the window's `IDropTarget`; each `DragOver` runs a live frame (`ui_live_frame`, `ui_ctxmenu.c`) with the pointer at the drag, so the hover the user sees decides the target (`dnd_row` after each sidebar row in `ui_chrome.c`). The drop starts a file job through `act_drop_files` (`ui_actions.c`); the shell's OLE thread only calls into the UI thread, which owns every job and all drawing. Test hooks (test mode only): `WM_COPYDATA` with `dwData` 0x444E44 and the commands `enter`, `over`, `drop`, `leave` and `drag`; the snapshot gets a `dnd` part. |
| `src/imgdec.c`, `src/imgdec.h` | One picture decoded by Windows' own decoder (WIC) on a worker thread of its own, scaled down to the box the stage shows (never up, never past 4096 on an edge), premultiplied while scaling and straight RGBA out. `imgdec_start` returns a refcounted job; the window polls (`imgdec_poll`) and never waits; `imgdec_release` is safe while the thread runs, and the thread frees the job if the window let go first. The WIC class and format GUIDs are written out, so the exe needs no new import library. |
| `src/ui_compare.c` | Blink Compare: the two selected pictures on top of each other in the content pane (`cmp_view` replaces `content_body` while `cmp_open`). A is the older file by modified time. Divider and keys (`cmp_keys`, called from `global_keys` first so the view owns the keyboard), Space held shows B, the Blink button flips every 0.5 s with a wakeup per flip and no other frames. Textures are made on the UI thread from finished jobs (`poll_sides`); a larger stage decodes again after 250 ms. `cmp_can_open` gates the "Compare Pictures" row of `ui_actions.c`; `app_navigate` calls `cmp_close`. Test hooks (test mode only): `WM_COPYDATA` with `dwData` 0x444D43 and the text `open` or `close`; the snapshot gets a `cmp` part (`b_qpc`: when the first frame showing B alone ended). |
| `src/chrome_win.c` | The header as the title bar: subclass messages (`WM_NCCALCSIZE`, `WM_NCHITTEST`, min/max size, activation, the maximize button's non-client hover and click), the three window buttons, inactive dimming, DWM border colour, window icons, and the `"chrome"` part of the test snapshot (window and client rectangles, buttons, header controls, border colour, hover). Header code calls `chrome_nodrag_last()` after each control. |
| `src/dio-file-manager.rc`, `src/dio-file-manager.ico`, `design/icon/` | The embedded icon, its source and the script that builds the frames. |
| `src/treemap.c`, `src/treemap.h` | The squarified treemap layout of the disk tree (areas by size, no overlap). No CUI, no Windows; `tests/test_treemap.c` tests it alone. |
| `src/ui_tree.c` | The disk tree view (Ctrl+3, third toggle of the view-options menu): first-level rectangles with one nested level, the drive's free space and "System and unreadable" blocks, selection and keys, tooltip, the rename box anchor. It asks the folder-size engine for the sizes (`fsz_want`, also for nested folders) and keeps no sizes of its own. The release exe is 670,720 bytes. |
| `src/fs.c`, `src/fs.h` | Reading folders, the places (known folders) and the drives. |
| `src/folderview.c`, `src/folderview.h` | Global defaults and per-folder view/sort overrides (nearest-ancestor inheritance, independent view and sort resolution, 512-entry LRU cap with read-side recency refresh, debounced cross-process-merged atomic writer for `view.txt` and `folder-views.txt` under `%APPDATA%\dio-file-manager`). Pure Win32/C, no CUI; `tests/test_folderview.c` (`dfm-folderview-tests`) tests it alone. |
| `src/foldersize.c`, `src/foldersize.h` | Folder sizes: every directory is its own task for 8 below-normal worker threads (`NtQueryDirectoryFile`; nested tasks go first so one shown folder is walked by all of them, shown folders in display order; junctions and links not followed). Entering a folder (`fsz_view`, then `fsz_want` per child) measures every child again: the last known value stays readable while the new one is measured, a child whose measurement began after the folder was entered is not walked again (every walk and every view takes a number from one counter, so nothing depends on a clock), and a child inside a walk that is still running waits for it (`adopt`); one the walk never reached is measured on its own when the walk ends. A walk is cancelled when the view moves to a folder that is not below its root. A folder whose listing fails (no access, a path too long for the walk buffer) is stored as `FSZ_DENIED` (no size; the Size cell stays empty), and its parent still sums what was read. Only fixed drives are measured. Each finished folder is stored in an in-memory LRU cache (65,536 entries, 24 MB); shown or running entries are never evicted. There is no drive watcher and no timer: a manager thread only throttles the wake-up of the window (at most every 100 ms), so with nothing measured the engine uses no CPU. No CUI. |
| `src/growth.c`, `src/growth.h` | What grew: the weekly size snapshots of the fixed drives (`%APPDATA%\dio-file-manager\growth.txt`, at most 5 a drive, 512 KB), the background walk that makes them (below normal priority, 6 s after start, every 6 hours when a drive's newest snapshot is 18 hours old or more) and the growth figures (`growth_total` per frame, `growth_rows` for the popover). It reads directories with `fsz_read` of `src/foldersize.c`. No CUI. |
| `src/ui_growth.c` | What grew in the window: the "+18.4 GB" chip and the lighter part of a drive's bar in the sidebar, and the popover of the folders that grew. |
| `src/watch.c`, `src/watch.h` | The live folder: one worker thread per open folder holds a `ReadDirectoryChangesW` (no subtree; file names, folder names, attributes, size, last write; shared for read, write and delete) and settles a burst (200 ms after the last change, 500 ms at most between two), then sets a flag and posts `WM_APP+8` (`WM_DFM_WATCH`). Idle it waits with no timeout: no timer. The window's `poll_watch` (`main.c`) turns the flag into `app_reload_quiet` when no listing runs; a quiet listing that fails (folder deleted, drive gone) runs `app_reload`, which shows the unreadable-folder page as F5 does. A "modified" event for a subfolder (its own time moving; NTFS reports it late) and growth events of this program's own copy temp files (`.<name>.dfm-copy-<pid>-<n>.tmp`) are ignored. The folder's handle is registered for device notifications and is closed on `DBT_DEVICEQUERYREMOVE` (answered after it is closed), when Eject Drive is pressed (`watch_close(true)`), and when the folder is left; `DBT_DEVICEQUERYREMOVEFAILED` and a refused eject watch it again; `DBT_DEVICEREMOVECOMPLETE` asks for one more listing, which shows the unreadable-folder page. A read that ends with `ERROR_NOTIFY_ENUM_DIR` (events lost) counts as a change and the watch is armed again. Test snapshot: `watch` (1 while a watch exists), `watch_events` (settled bursts so far), `watch_ms` (first change of the latest burst to the new listing in place); `DFM_TEST_EJECT_HOLD=<file>` keeps a sandbox eject pending while the file exists. |
| `src/ops.c`, `src/ops.h` | File work on worker threads: copy, move, trash, delete, rename, new folder, conflicts. |
| `src/clip.c`, `src/clip.h` | The Windows clipboard for files (CF_HDROP and "Preferred DropEffect"), and the same two blocks for a drag. |
| `src/trash.c`, `src/trash.h` | The Recycle Bin: list, restore, empty, undo of the last trash. |
| `src/search.c`, `src/search.h` | Recursive search below a folder on a worker thread. |
| `src/fresh.c`, `src/fresh.h` | Just Made: one worker thread with an I/O completion port and `ReadDirectoryChangesW` handles (names only) on every fixed drive (one recursive handle per top folder, or one for a drive with more than 150 top folders); a record per new file in a hash table (at most 60,000), pending until a batched stat (one directory listing per run of four or more files of a folder); groups built on demand by sorting the records, sibling and subfolder groups merged upward; the window is woken only when the list is open or the badge changes. |
| `src/recent.c`, `src/recent.h` | Recent files from the Windows Recent folder. |
| `src/agent.c`, `src/agent.h`, `src/ui_ghost.c` | Agent names. `agent.c` has no UI: it looks for `claude`, `codex`, `gemini`, `ollama` on PATH and in the usual install folders (`agent_detect`, run when the feature is first used and when the picker opens, never at start), keeps the choice in `%APPDATA%\dio-file-manager\agent.txt`, builds the prompt (`agent_build_prompt`, with a snippet of plain text files), runs one job as one hidden process in a Job Object (prompt on stdin from a writer thread, answer from stdout, 3 minute timeout, Cancel kills the tree, a posted `WM_NULL` wakes the window on the end), reads the answer (`agent_parse_names`, tolerates fences and chatter) and makes names safe (`agent_clean_name`, `agent_looks_machine_made`). Why is this here: `agent_build_why_prompt` and `agent_parse_why` (agent.c), `ui_ghost_why`, `why_watch` (the 4 s offer) and `why_card` (ui_ghost.c), `act_trash_selection` (ui_actions.c); the offer switch is `why_offer=0` in agent.txt. `ui_ghost.c` owns the bar, the picker popover, the grey names (`ui_ghost_for`, `ui_ghost_hit`), accept all as one batch on a worker thread with an Undo toast, and the F2 suggestion. Tab is taken in the window procedure (`ui_ghost_grab_tab`; `ui_ghost_f2_tab` in the F2 box). The bar's rectangle (`ui_ghost_bar_at`) is excluded from the selection box (`ui_band_begin`, `ui_ctxmenu.c`) and from the grid's clear-selection. Test hooks (test mode only): `DFM_TEST_AGENT` (command line of a stand-in agent), `DFM_TEST_NO_AGENTS` (hide the real ones), `DFM_TEST_AGENT_TIMEOUT_MS`; the snapshot gets a `ghost` part. |
| `src/ui_what.c` | What is this: one explicit request, shared agent evidence and picker, a wrapped popover beside the item; no storage or background generation. |
| `src/shell.c`, `src/shell.h` | Open, Open With, Open in Terminal, Properties, Copy Path. Open in Terminal starts its process on a worker thread (`act_open_terminal`, `ui_actions.c`), so the window answers the whole time; a failure comes back as `WM_APP+20` (`WM_DFM_TERMINAL`) and the window shows the toast. |
| `src/defaultfm.c`, `src/defaultfm.h` | Use as Default File Manager: HKCU registration with exact restore, the launcher, Explorer-style requests, the Explorer fallback. |
| `tests/` | Console tests of the non-window parts, on a sandbox under `.agent-work/`. |

The window code calls the other modules; they never call CUI. Work that can take long (copy,
move, trash, search, folder sizes, thumbnails) runs on its own thread, and the window polls
its state each frame (`cui_request_wakeup` while it runs).

`ui_ctxmenu.c` isolates the CUI internal popup and list-row hit calls. CUI's
data-grid row does not update `last_id`, so `cui_last_rect` cannot identify that row.
The same adapter registers the window's frame callback for CUI's native modal
resize loop. It finishes pending layout before allocating screenshot buffers,
so both growing and shrinking use the current pixel dimensions.
Search results keep their own listing. Trash completion drops missing results and refreshes
the saved folder; reload and Undo rerun the query without closing it.

Mouse back and forward (`WM_XBUTTONUP`, `WM_APPCOMMAND`) and the keyboard's `VK_BROWSER_BACK`/`VK_BROWSER_FORWARD` key messages (taken before CUI, which would consume them) are caught in `main.c`'s window hook, counted, and
run through the same history as Alt+Left and Alt+Right in the next frame (`mouse_nav`). With a popup open the press closes it instead, and the operations popover's own flag is cleared too (`act_dismiss_popups`), or the header would reopen it every frame.
Alt+Enter opens only Properties; plain Enter opens an item only without modifiers.
The running-job header control is one clickable progress ring; its popover names
the copy and offers Cancel. When the last job ends, `cui_status_spinner` shows a check (or a cross if a job
failed; a cancelled job counts for neither) in its place until it dissolves. Real-input action checks and private-desktop shell
substitutions are documented in `tests/README.md`.
`ui_zoom.c` owns the continuous view value `A.zv` (0 to 5; `A.zoom` is the stop it rounds to and selects the mode and
layout style), the 150 ms ease-out glide of the shortcuts, the 120 ms fade-in of a mode switch, and the animations setting
(`SPI_GETCLIENTAREAANIMATION`), backed by `src/folderview.c` for global defaults (`view.txt`) and per-folder view/sort overrides
(`folder-views.txt`). Startup restores each folder's resolved view and sort unless `--view grid|list` or `--zoom N` overrides the
in-memory session default. `ui_grid.c` draws the four
icon stops and the column-major List stop; `ui_list.c` keeps Details and its
place-specific columns, including Location for search. `ui_ctxmenu.c` also isolates
CUI's scroll-input consumption and virtual horizontal columns. List maps the ordinary
wheel sideways; Ctrl+wheel is consumed before the file view scrolls. The popover uses
CUI's slider without a step. `ui_grid.c` also runs the reflow glide: before the cells are built `glide_plan` compares
the layout with last frame's, anchors the scroll to the top item and stores per-item offsets, sizes and opacities
(horizontal in document pixels, vertical in rows); while it runs the cells are drawn by an overlay (`ui_overlay_set`
in `ui_ctxmenu.c`) at their offset places and the canvases only take input. An item that stays in its row glides with
its width and height; an item that changes row is drawn twice for the 150 ms, as a ghost at its old place with opacity
`a * (1 - p / 0.5)^2` (gone at half of the glide) and at its new place with `a0 + (1 - a0) * ease` (cubic ease-out over all of it), so the two add up to at least about 82%.
Names never overprint: `mask_labels` holds back the name of a copy that is less opaque where it comes within 12 px of the name of a more opaque copy (all of it at 4 px or less), so a glider's name stays whole and a fading copy yields; the icons and the fades are untouched.
A ghost carried into a second change is rebased on the scroll the anchor moved to, and on the frame of a change the glide draws with the anchored scroll (`force_sy`), because the list clamps the jump to last frame's content height. Input
during the glide tests the drawn places and takes the most opaque item under the pointer. Animation frames are asked for with `cui_request_redraw`, so they run at the display rate,
and nothing is requested once the glide has ended. Thumbnails request the displayed device-pixel edge; while `A.thumb_settled` is false the nearest existing
thumbnail is scaled and no new size is requested.
In `--test-state` mode the app also writes `<base>.frames`, one line per drawn frame (time, frame number, value, icon px,
columns, gliding, probe item, probe x and y in document pixels, build ms; the probe is the last built item that is on
screen) and, while a glide draws, one `D` line per overlay frame with every drawn item's place, size and opacity, and the box and opacity of its name. The JSON gains `zv`, `icon_px`, `content_w`, `cell_h` and `probe`. `--zoom N` starts at a value;
`DFM_TEST_STRIP=<dir>` saves up to 14 pictures of a glide or size change; `DFM_TEST_GLIDE_MS` slows the glides.

`tests/use/view_smoke.py` imports the Win32 driver from `input_smoke.py`, runs on the
private desktop and redirects APPDATA into its sandbox for restart checks. It covers
slider drags, shortcuts, persistence, selection/opening, column order, special places,
search and a 50 ms input-message limit while scrolling 20,000 items at every stop.
Clipboard-preserving checks acquire the shared Windows mutex
`Local\DioFileManagerClipboardTest` before saving any formats and hold it through
restoration; the wait is capped at 15 minutes. The helper lives in `clipboard_guard.py`.

## Build and install

From the repository root, build the app and console checks together:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config MinSizeRel -j 8
```

The post-build guard refuses an executable over 819,200 bytes (800 KB).
Install for the current Windows user. No administrator access is needed:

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

Open **Dio File Manager** from Start. It opens Home in grid view and follows the Windows theme.
Updating preserves an open instance: rename its exe to `dio-file-manager.old.exe`
and copy the new exe to the normal path. Remove an older backup only when it is
not running; never close the user's window. For automated install checks, run the
installed executable on `correct/hidden.py`'s private desktop with isolated `APPDATA` and
`--test-state BASE`; the resulting PNG proves that copy created a working window.

The window has no native caption; the border colour and the system menu follow the app's Light/Dark/System choice. System mode handles
`WM_SETTINGCHANGE` immediately, including while the app is idle. Sidebar highlights
belong only to the current or hovered row; unselected navigation groups never inherit
CUI's retained selection. List rename anchors use the actual visible row rectangle,
including the header and scroll offset, to open below their row.

`tests/use/input_smoke.py` checks three pixel sizes during Windows' modal sizing
loop before mouse-up. On the inactive desktop Windows reads the physical cursor,
so the driver applies mouse positions with `SetWindowPos`; physical edge dragging
is not covered by this automated check. It captures each held-size frame and checks
its dimensions and right-edge fill. Clipboard checks use the shared Windows mutex
`Local\DioFileManagerClipboardTest`, with a 15-minute wait, from saving all formats
until restoration finishes (including nested checks and exception paths).

## Default file manager

`src/defaultfm.c` registers the app as Windows' folder handler for the current user (HKCU only).

- Keys written under `HKCU\Software\Classes`: `Folder\shell\open\command`, `Folder\shell\explore\command` and, for
  Win+E, `CLSID\{52205fd8-5dfb-447d-801a-d0b52f2e83e1}\shell\opennewwindow\command` and `...\shell\open\command`
  (Windows' own copy of the class has both verbs, each with a DelegateExecute of the class itself, and "open" is what a
  launch without a verb gets). Each gets the default value `"<launcher>" "%1"` (Win+E: `"<launcher>"`) and
  `DelegateExecute` = empty string.
- Saved state: `HKCU\Software\Dio File Manager\DefaultFileManager` with `App`, `Launcher`, `Args` and
  `Saved\<i>` for each key: `Path`, `Existed`, `Top` (the first key the registration created) and `Values`
  (a copy of every value with its type). Turning off restores the values, or removes the keys it created (each
  key from the leaf up to `Top`, and a parent only while it is empty, so another program's entries beside ours stay).
  Turning off tries to mark the record before restoring the keys, and reads the saved values even when it cannot
  write the marker. A partial restore keeps the record and launcher so the
  next turn-off can retry. A successful turn-off deletes the record and removes the launcher as described below.
  A saved value that cannot be read or a command that cannot be restored is a failure. Only an absent record
  means "remove what is ours". While
  the record is left, or any command is still ours, the switch reads as on, so the next click retries turning
  off and a turn-on never replaces the record.
- The launcher is a copy of the exe named `dio-file-manager-launcher.exe` in `%LOCALAPPDATA%\dio-file-manager`.
  `main()` checks its own file name first. The launcher waits for the shared executable swap lock before starting the
  registered app with the same arguments. Folder-open and Win+E recovery hold the registration and swap locks
  from the missing-app check through registry restoration. They release the swap lock before messaging the resident.
  A normal start refreshes the launcher by content on a background thread for the registered app with an
  active registration. It restores a valid moved-aside launcher if the canonical copy is missing. Replacement
  stages a new image beside the launcher before stopping any resident. An existing launcher is refreshed with
  single-step `MoveFileExW` (`MOVEFILE_REPLACE_EXISTING`). If a mapped launcher on another desktop prevents replacement, the working file stays in place
  and a later start can retry. If Dio stopped the local resident and replacement fails, it restarts the old launcher.
  PowerShell updates use the same swap lock as the in-app updater.
- Win+E (`src/resident.c`, shared registry helpers in `defaultfm_int.h`): `main()` first asks `resident_main`, which
  takes over only for `--resident` (the Run entry's command). The resident process has one hidden top-level window
  (a message-only window gets no `TaskbarCreated` broadcast), registers Win+E with `RegisterHotKey`, and on
  `WM_HOTKEY` starts the saved App with the arguments after `--resident`. One instance per user (named mutex
  `Local\DioFmResident`). `resident_keys_set` saves `DisabledHotkeys` once (`State\Saved\DisabledHotkeys`:
  `Existed`, `Type`, `Value`; an existing record is never replaced), appends E and writes the Run value;
  `resident_keys_restore` puts the saved value back exactly and removes the Run value. `defaultfm_enable` stops a
  running process before it replaces a different launcher (a bridge left over from a turn-off is ended first, and
  the pending cleanup entry is dropped), then sets the keys and starts the process;
  `defaultfm_disable` attempts to restore the hotkey keys even when a shell command fails. When all writes succeed it calls `resident_release`. A
  process that holds Win+E stays on as a bridge (it sends `MSG_RELEASE` to the hidden window) that opens Explorer on
  Win+E and ends when the Explorer process behind `Shell_TrayWnd` ends (a wait on its handle in the message loop;
  `TaskbarCreated` only names an Explorer to watch when there was none). The bridge removes the launcher as it
  exits. A RunOnce entry invokes `--cleanup-launcher` if sign-out stops the bridge first. An explicit turn-off uses
  the current app for cleanup when its bytes differ from the launcher. Failure to schedule cleanup makes turn-off report an error.
  Cleanup runs without a window and checks that registration is off and the resident has exited. A process that
  never held Win+E is stopped and the launcher is removed at once. In a check,
  `--test-state` redirects `Advanced`, `Run` and `RunOnce` next to `Classes` and `State`, the process logs to
  `BASE.resident` (`pid`, `hotkey-ok`, `hotkey-busy <error>`, `taskbar-created`, `hotkey-open`, `hotkey-gone`,
  `bridge`, `bridge-open`, `bridge-exit`, `take-window`) and takes
  Win+Ctrl+Alt+Shift+F23 instead of Win+E.
- Show in folder (`take_window` in `src/resident.c`, `defaultfm_take_window` in `src/defaultfm.c`): the resident process
  holds an out-of-context `EVENT_OBJECT_SHOW` hook and starts the saved App with `--take-window <hwnd hex>` and its own
  arguments for each top-level `CabinetWClass` window it has not handed over in the last 30 s, unless it is a bridge.
  `main()` handles `--take-window` before any UI: `defaultfm_take_window` checks the switch, reads the folder and the
  first selected item through `IShellWindows` -> `IWebBrowser2` -> `SID_STopLevelBrowser` -> `IFolderView2`, posts
  `WM_CLOSE` to the window and returns a folder request; false (not a folder on disk, gone, too long) exits with
  nothing shown. In a check the class is `DioTestCabinetWClass`, the folder and selection come from the stand-in's
  title, and `BASE.opened` gets `take-closed` or `take-left`.
- Requests: `defaultfm_request` turns the arguments into a folder (with an optional name to select), a place
  (Recent, Trash, This PC), Home or a fallback. The shell sends `C:\` as `"C:\"`, which arrives as `C:"`; trailing quotes are removed.
- Loop guard: the same Explorer request twice within 2 s is refused (`fallback.txt` in the launcher folder, exit 4).
- Test hooks, only with `--test-state BASE`: `DFM_TEST_REGROOT` (registry root under HKCU with `\Classes` and `\State`),
  `DFM_TEST_LOCAL` (launcher folder), `DFM_TEST_EXPLORER` (command that stands in for Explorer; the real one is
  never started). `BASE.opened` lines: `pid`, `arrive-folder	<path>	<select>`, `arrive-home`, `arrive-place	<loc>`,
  `explorer	<cmd>`, `refused`, `restored`. The CLI accepts `--default-fm on|off|status|reset-wine`.
  `status` exits 10 when off. Unknown or missing subcommands exit 2. Enable, disable, refresh, cleanup and
  `reset-wine` share a per-user mutex. Recovery removes E from `DisabledHotkeys` only while the default is off
  and Dio has released Win+E.

## Jobs, Recent and removable drives

Each paste starts an independent operation. The header ring summarizes active jobs by
bytes (item counts for jobs without a byte total). Its popover lists each job with its
own progress and Cancel action. Conflicts are answered one job at a time; other jobs
continue. A destination created by another job while a copy is in flight also raises
the conflict dialog, before the temporary copy can replace it. Closing the window
cancels and joins active file workers, removing incomplete copies.

Recent's item menu offers **Remove from Recent**. A worker removes every Windows
Recent shortcut pointing at the selected targets, including duplicate shortcuts.
The targets are never deleted. This action has no Undo.

Only `DRIVE_REMOVABLE` sidebar rows have an **Eject Drive** button. A worker rechecks
the drive type, finds its disk device by its Windows storage device number and asks
Plug and Play for safe removal (`CM_Request_Device_EjectW`). Windows can refuse a busy
device; the app leaves its row visible and shows an error. A successful request removes
the row and leaves a folder on that drive. Fixed and network drives are refused by the
backend as well as excluded from the UI. No network disconnect API is used.

The input harness can opt into sandbox sources only with `--test-state`:
`DFM_TEST_RECENT` names a folder of sandbox `.lnk` files; `DFM_TEST_DRIVES` names a
text file with `letter drive-type label` rows (for example `Y 2 Sandbox USB`);
`DFM_TEST_EJECT_LOG` replaces the physical eject with a log of requested drive roots.
A sandbox drive list always disables physical eject, even if its log is missing.
The copy checks use the existing `DFM_TEST_COPY_DELAY_MS` callback delay (at most 100 ms)
for observable concurrent progress on fast disks. Recent and drive overrides require `--test-state`.

## Folder sizes: test hooks

The test snapshot (`--test-state`) has `sizes` (for each folder in the view: name, 0 nothing / 1 value / 2 measuring, text),
`fsz_open` (folders of the view whose work has not finished), `sel_pending` and `pill` (the status pill's text), `toast_rect` and `pill_rect` (x, y, w, h of all toasts together and of the pill; zeros with none) and the window size `vw`, `vh`.
`DFM_TEST_FSZ_DELAY_MS` (test mode only) sleeps that long before each folder walk, so a check can read the measuring state.
`tests/test_foldersize.c` (CTest target `dfm-foldersize-tests`, 54 checks) tests the engine alone; `tests/use/foldersize_smoke.py` tests the window.
The engine has checks-only hooks: `fsz_test_delay` (slow each folder), `fsz_test_cap` (a smaller cache), `fsz_test_reads` (directory reads so far),
`fsz_test_peak` (most reads at the same time) and `fsz_test_entries` (entries and bytes held).
