# Design

## Automatic updates

Updates use the existing version footer and Main Menu. Idle chrome has no banner or spinner.
The footer keeps its 32 px height and muted 12 px version; clicking it opens the update dialog.
An available release replaces the long local-build identity with “Update” and an accent version badge.
A 6 px accent dot on the existing Main Menu button carries this signal when the sidebar is hidden.
The last menu row reads Check for Updates, Update to vX.Y.Z, or Restart to Update. Check always
fetches again, including after Skip Version. The footer and dot remain visible for a staged ready update.
One eight-second toast offers Update for each unskipped release.

The 280 px dialog puts Download Update beside Later, then Skip Version beside Release Notes.
Opening the dialog, menu or sidebar dismisses the arrival toast so it cannot cover their controls.
One 8 px gap column keeps the dialog within the minimum 360x280 window. Download shows its
percentage above progress, with Cancel and Later together. Dialog input never acts on files behind it. Only verified bytes expose Restart to Update.
Restart refuses active file work and other windows of this installation. A failed successor leaves the old window usable
and reports Update rolled back. Downloads and restarts each require the user's click.
Restart preserves the current place, safely quoted drive roots or spaced paths, and the System theme preference.
Local bootstrap builds label this surface Local update preview and use a separate update-local.txt profile.
The v0.1.14 target is a shipping build with only the GitHub feed.

The 819,200-byte executable cap remains unchanged. MinSizeRel uses whole-program optimization across the app and CUI.
Text uses runtime Windows fonts (Segoe UI and Vazirmatn, falling back to Segoe UI). CUI_DEFAULT_FONTS is OFF;
only the existing Lucide icon font is embedded.

## Crash recovery and menus

Context, sidebar, path and Main Menu commands run after their menu construction scope ends.
Navigation, Unstar and sidebar removal therefore cannot invalidate the menu being drawn.
Trash uses the item/background choice from the current right-click, and selection changes take effect immediately.

After an unexpected close, the next ordinary window offers one neutral ten-second “Closed unexpectedly” toast
with “Report…” and a session-only Crash Report row above the update row in Main Menu.
The 304 px dialog explains that the report stays on this PC and contains no file names or paths.
Copy Report copies the exact saved report and dismisses it only after a successful copy; Open File keeps it available;
Dismiss removes it. Escape closes the dialog while leaving the menu entry available for this session.
Menus, dialogs and the sidebar sheet dismiss the toast. Update arrival toasts wait until the crash notice/dialog closes,
without marking the update as delivered. A second window cannot claim or remove the first window's report.
Healthy launches show no crash controls. There is no upload, telemetry, screenshot or memory dump.

Dio File Manager works and looks like GNOME Files (Nautilus 46/47, libadwaita),
painted in Dio's colours so it feels like Dio Tools. Omid's words (2026-11-13):
«دقیقاً کلون همون gnome file manager رو با cui برام بساز ... از ترکیب رنگ و
الگوهای dio استفاده کن که حس و حال dio-tools رو داشته باشه.»

The colour values come from Dio Docs' token master (`E:\w\dio-docs\src\data\tokens.json`,
the Halo palette). CUI's own rules (`docs/design.md` in CUI) hold where this page says nothing.

## Window

```
+------------------+---------------------------------------------------------------+
|              [=] | [<] [>]   [ (home) Home  >  Documents  > ]   [search] [grid|v] |  header rows, 46 px
|------------------|---------------------------------------------------------------|
| (clock) Recent   |                                                               |
| (star) Starred   |   [folder]   [folder]   [folder]   [ pdf ]   [ img ]          |
| (home) Home      |    Music     Projects    Papers   report.pdf  photo.jpg       |
| Desktop          |                                                               |
| Documents        |   [ txt ]    [ zip ]                                          |
| Downloads        |   notes.txt  backup.zip                                       |
| Music            |                                                               |
| Pictures         |                                                               |
| Videos           |                                 ( "report.pdf" selected 2.4 MB ) |  floating status pill
| Trash            |                                                               |
| ---------------- |                                                               |
| Local Disk (C:)  |                                                               |
| Data (E:)     ^  |                                                               |
| + Other Locations|                                                               |
+------------------+---------------------------------------------------------------+
```

- **Two panes.** The sidebar (240 px by default; the user drags its edge, see "Sidebar width") and the content pane. Each has its own header row of 46 px,
  as in libadwaita's split view. There is no Windows title bar: the client area starts at the
  window's top edge and the header rows are the title bar, in our colours (`src/chrome_win.c`).
- **Sidebar header:** the main menu button (`menu` icon) at its right end.
- **Content header:** back and forward on the left; the path bar in the middle (CUI `cui_path_bar`,
  a home icon on the first segment when inside Home, a menu on each chevron; Ctrl+L or a click on
  the empty part turns it into a text field); on the right a search toggle and the view-options button.
  The path bar takes all the width between Forward and Search, less about 32 px of empty header for dragging the window
  (there is no grid or list button in the header). The view-options button shows the current view's icon (grid or list)
  and a small down chevron, as GNOME Files 43's view menu button did; it is 66 px wide, not the sliders icon, which looked
  like the main menu's settings. Its menu (sort by name, size, modified or type; reversed order; show hidden files) opens
  with the view choice: two linked toggle buttons side by side, grid and list, the current one highlighted. A click switches
  the view at once and the menu stays open. Next is a continuous view-size slider, value 0 to 5: Details at the left, then List,
  Small icons, Medium icons, Large icons and Extra large icons at the right. The thumb stays wherever it is
  released; it never snaps. The mode name under the slider is the nearest stop, and six ticks only mark the stops.
  The mode (Details, List, icons) switches at the midpoints 0.5, 1.5, 2.5, 3.5 and 4.5, and the new view
  fades in over 120 ms (the old view is not cross-faded). In the icon range the icon edge, the cell and the label
  size follow the value smoothly: 32, 64, 96 and 144 px at the values 2 to 5, a straight line between them;
  16 px in List.
  View Options opens with the shared micro-motion (120 ms cubic ease-out, 5 pt travel from its button edge, 72% to 100% opacity, unscaled rounded corners, 0 ms instant close).
- **Sidebar rows:** Recent, Starred, Home, Desktop, Documents, Downloads, Music, Pictures, Videos,
  Trash; a hairline; each drive by its label and letter ("Local Disk (C:)"), with an eject button
  for removable drives; "Other Locations" last (all drives with their used and free space).
  Rows are 36 px, a 16 px Lucide icon and 14 px text, radius 10, 6 px inside the pane edge.
  The current place is filled with the `selected` colour; hover with `hover`.
  A drive with a known size shows how full it is: a 3 px bar with rounded ends under its label, from the label's left edge
  to the row's right padding (it stops before the eject button on a removable drive). The fill is the accent colour and turns
  danger red above 90% used, as the meter in Other Locations does; the rest is CUI's muted track. The label and the bar sit in the
  same 32 px row (CUI's nav item keeps its label centred, so the bar fits under the text's descenders). Selected and hovered rows
  keep both. No numbers are written in the row: its hover tooltip reads "199.5 GB of 238.2 GB used (84%)" (the unit by the
  drive's size, as in Other Locations). A drive without a size (an empty card reader, a network location) has no bar and no tooltip.
  The bars change with the drive list, which is read at start and each time Other Locations opens.
  Trash shows an item-count badge when nonempty. CUI has no empty-bin icon,
  so the icon stays the same when the bin is empty or full.
  **Adding and removing rows** (GNOME Files' bookmarks). Add: right-click a folder, in a folder, Recent, Starred or search
  results, and choose "Add to Sidebar" (only for one folder, and not when the sidebar already has a row for it); Ctrl+D adds the
  open folder (not in Recent, Starred, Trash, Other Locations, search results or while a text field has the keyboard).
  An added folder is a row with a folder icon and the folder's name (a long name is cut in the middle to fit one line, the whole
  path is its tooltip), after Trash and before the drives' hairline, in the order added, with no duplicates (a visible place or
  drive counts; one folder written two ways, with a trailing backslash, `.\` parts or other letter case, is one folder); a toast says "Added to Sidebar" or "Already in the Sidebar". Remove: right-click any row except Other
  Locations and choose "Remove from Sidebar" (default places and drives too). While any default row is hidden, the same menu
  ends with "Show Hidden Places", which brings all of them back; Other Locations and the empty space of the pane offer only
  that item then, so a sidebar emptied down to Other Locations can always be restored. The hairline is drawn only while a row
  is above it. The rows are kept in `%APPDATA%\dio-file-manager\sidebar.txt` (`hide <key>` and `add <path>` lines, written
  at once and replaced as a whole), kept across restarts. A line longer than a path is skipped whole. When a save fails, the row
  still shows for this run and the next Add of that folder saves it. An added folder that is gone (or on a missing drive) is dimmed to 50%
  and still clickable: the click gives the usual "That folder does not exist" toast; a network folder is never asked about, so
  it never dims. At most 200 added folders. Not in the sidebar: dragging a folder to add it, reordering, renaming a row.
- **Sidebar version (#11):** the running build sits in a separate 32 px footer below the scrolling rows,
  16 px from the left edge, in 12 px body type and the theme's muted text colour. It stays at the bottom,
  including in the narrow-window sheet, and never covers a row. An exact release shows its tag (`v0.1.11`);
  a local build uses the highest release tag in the repository, including tags outside its ancestry,
  and adds its short commit (`v0.1.11 +abcdef0`, plus `*` for uncommitted changes).
  The build refreshes this identity each time; the release workflow passes its selected tag before creating it.
- **Grid view (default):** cells about 112 px wide; a 64 px icon above the name; the name centred,
  up to two lines (GNOME Files 47 has three: lines 3, wrap word-char, ellipsize middle; three lines make the
  reflow motion check fail, see NAME_LINES in ui_grid.c), the ellipsis in the middle of the last line, so a longer name
  keeps its start and its end and the extension stays visible; the whole name is in a tooltip under it (wrapped inside its box). Folders are drawn filled in the accent colour (a back flap a step darker), not as
  outline icons. Files are a page with a folded corner, with a small type label ("PDF", "JPG")
  or a Lucide type icon; image, video and PDF files show a thumbnail (aspect kept, rounded corners, soft shadow) once it
  is read, only for the cells in view, with the page icon until then. The icon stops use 32, 64,
  96 and 144 px icons (values in between interpolate); Medium (64 px, value 3) is the default. Small puts the name beside the icon.
  Thumbnail requests match the displayed edge, including the display scale.
- **App file icons (default on):** associated files show the icon of the app Windows uses to open them across
  Grid, List (16 px) and Details (16 px). Folders use Dio's filled accent icon in Grid and List and its
  outline icon in Details. Unassociated or extensionless files keep Dio's built-in page/type icon.
  Images, videos and PDFs in Grid and List prefer real thumbnails and fall back to the app icon when
  no thumbnail exists. ICO files always use the per-file icon path. Per-file types
  (`.exe`, `.lnk`, `.ico`, `.scr`, `.cur`, `.ani`, `.url`) resolve per file (and by Shell id in Trash);
  ordinary extensions share one cached icon texture across all matching rows, loaded on a background STA
  worker that notifies the window on completion (zero idle polling). In Grid (`>= 32 px`), high-resolution app
  icons fit centred with aspect preserved inside 88% of the icon box with sharp corners and no drop shadow;
  legacy low-resolution (`<= 48 px`) icons at Large/Extra Large sit crisp (at most 1.25x native) centred inside
  Dio's folded-page silhouette without text or glyph. Hidden (38%) and incoming (50%) items dim via opacity;
  selection never tints full-color app icons. The main menu's **Show App Icons** toggle (between Show Hidden
  Files and Match Across Keyboards) switches them off or on in all open windows and saves the optional
  `file-icons` line in `view.txt`. Refresh and Windows association changes clear the app icon cache.
- **Reflow glide:** when the window width or the view size changes the number of columns, every visible
  item moves to its new place in 150 ms (cubic ease-out): quick enough to feel light. An item that stays in its
  row glides, and its width and height glide with it. An item that changes row crossfades: its old copy fades out where it
  was and is gone by the middle of the 150 ms (squared fade), while its new copy fades in where it goes over all of it,
  so duplicates show only in the first third and the grid never dims below 75% of its items' summed opacity. Only items at full
  opacity are kept apart; a fading item may overlap others while it is translucent. Names never print over each other: a fading copy holds its name back where it comes near the name of a more opaque one. A click lands on the most opaque
  item under the pointer, never on a fading ghost.
  A second change during a glide starts from the positions and opacities drawn at that moment. Only the visible items
  (at most 1,024) move, and the scroll position keeps the item at the top of the view at the top. Cells keep their
  real rectangles for clicks and keys; only the drawing is offset. With animations off the columns change at once.
  While the size is still changing, thumbnails of the nearest size are scaled; the sharper size is read 200 ms
  after the value stops.
- **List stop:** 16 px icons and names in 240 px columns, filled top to bottom then left to right.
  The wheel scrolls sideways. Only visible columns are built. A persistent 6 px horizontal
  scrollbar at the bottom uses the vertical scrollbar's colour and rounded ends, and can be dragged.
  Columns have 16 px top and bottom space. The menu's list toggle is lit in List and Details;
  the grid toggle is lit at the four icon stops.
- **View shortcuts:** Ctrl+wheel and Ctrl+plus/minus move one whole value up or down and glide there in 150 ms
  (cubic ease-out; a new press retargets from the current value); Ctrl+0 glides back to Medium.
  With Windows' "Animation effects" off (or `DFM_TEST_ANIMATIONS=off` in test mode) they jump.
  Wheel events retain their modifier state even when Ctrl is released before the next frame.
  The grid toggle (Ctrl+1) returns to the last icon stop; the list toggle (Ctrl+2) opens Details.
  **Per-folder view and sort:** changing the view mode, icon size or sort order saves it for the open folder
  and cascades to its subfolders by nearest customized ancestor (a subfolder's own change overrides its parent
  without altering the parent; uncustomized folders use the global default). Recent, Starred and Trash keep
  their own overrides (Recent and Trash default to sorting by date descending; Just Made stays in Details;
  Disk Tree stays temporary). Everything is kept under `%APPDATA%\dio-file-manager\` (`view.txt` holds the
  global default view, last icon stop, sidebar width and optional `sort` and `file-icons` lines; `folder-views.txt` holds up to
  512 per-folder overrides in LRU order) — no hidden files are written into user folders. One debounced
  background writer flushes changes atomically and finishes pending writes on exit, so dragging the slider
  never waits for disk I/O. In the View Options menu, a quiet footer row appears only when needed: **Set as
  Default** (when the open folder's view or sort differs from the default) updates the global default for
  uncustomized folders while preserving existing customized folders; **Reset** (when the open folder has its
  own override) removes that override and falls back to its nearest customized parent or the default.
  Presentation keeps CUI's normal event-driven display pacing. Idle windows wake only for
  input, timers or worker progress. Recycle Bin badge queries run on a worker.
- **Hidden files and folders:** when Show Hidden Files (Ctrl+H) is on, hidden files and folders (Windows
  Hidden attribute or names starting with `.`, in folders, search results and Disk Tree) draw dimmed —
  icons, folders and image thumbnails at 38% opacity (pre-blended flat against the tile surface on
  multi-shape icons so overlapping folder/file layers never double-blend or show internal seams),
  unselected names and Details cells at 48% opacity — with no extra badge or icon. Selected hidden items
  keep full-contrast selection text so they stay readable.
- **Selection:** the icon gets a rounded `selected` fill; the name gets an accent pill with
  `accent-fg` text. Click selects, Ctrl+click toggles, Shift+click selects a range. Dragging from
  anywhere but an item's icon or name text draws a rubber band: from the empty background,
  and from an item's blank part too (in Details and List the row beside the name text and the Size,
  Modified and Type cells; in the icon views the padding around the icon and the label, above and below them too: only the drawn icon and
  the name text are the item's own). A press on
  the icon or the name text never draws the box. A press on an item's blank
  part is an item press until the pointer has moved 4 px: a click selects that item and a double
  click opens it as on any part of the item, and only a drag turns into the box. In a Details row the
  name's blank part starts where the name text ends; a name that fills its column has none, but its
  Size, Modified and Type cells still do.
  A drag replaces the selection live with every cell or row the box touches;
  Ctrl or Shift adds to the selection saved at press time. Shrinking the box removes
  items outside it again. The box has an 18% accent fill and a one-device-pixel accent
  border in both themes. Holding it within 32 px of the top or bottom scrolls vertically;
  List uses the left and right edges. Its anchor stays in the document while scrolling.
  A background click clears the selection; item presses and right clicks keep their
  normal actions. The same selection works at every scale, in search and special places.
- **Details stop:** columns Name (16 px icon and name), Size, Modified, Type; sortable headers;
  folders first. Rows 36 px. The Size column shows a folder's real size (all files below it, logical bytes, junctions and
  symbolic links not followed), measured in the background, the folders on screen first. While a folder is still being
  measured its cell shows a muted "…" at the right edge; the number replaces it when it is in. Sorting by Size puts folders
  first and sorts them by size among themselves (files by size among themselves); it orders by size once, when every shown
  folder is in, and keeps the selection and the scroll where they were. Local drives only (network and removable drives
  keep the empty cell), folders in a normal listing only (not search, Recent, Starred or Trash), grid view unchanged. On by
  default. The rule, in Omid's words (2026-11-14): «برای اندازه پوشه‌ها نیاز نداریم که ریل تایم سایزشون دیده بشه و آپدیت
  بشه کافیه همون موقعی که وارد هر دایرکتوری می‌شیم ساب دایرکتوری‌های داخلش سایزشون به درستی دیده بشه». So:
  - Every time a folder is entered (opened, back, forward, parent, reload) each folder inside it is measured again. Until
    the new number arrives its cell shows the last known one (the pill says it is being measured), or "…" when there is none.
  - The list of the open folder is live (see "Live folder" below); the sizes are not. A folder's size is measured when its
    parent is entered, never again while the parent stays open: no drive watcher in the size engine, no timer, no re-walk
    after a change on disk. A subfolder that appears while the folder is open is measured once, as it shows up; the other
    subfolders keep the number they have. With nothing being measured the engine does nothing (idle CPU below 0.1 % of one
    core, also while other programs write to the drive). A folder changed on disk shows its new size the next time its parent
    is entered.
  - No waiting time keeps an old number: a folder changed on disk shows its new size as soon as its parent is entered
    again, also at once after it was left, and after a reload (F5, or the list made again when an operation ends). Only a folder
    whose measurement began after the shown folder was entered (a quiet re-listing: a copy running, or another program changing the open folder) is not walked again,
    and a folder inside a walk that is still running waits for that
    walk: entering E:\ and, right after, E:\w costs one walk of E:\w, not two. A folder made after that walk read its
    parent is measured when the walk ends.
  - A file or folder the program may not read counts as 0 bytes in the folder above it, which sums what it can read (the
    same as the folder properties in Explorer), so C:\Users still shows a size. The folder that cannot be listed (for example
    C:\System Volume Information, or a path too long for the walk's buffer) shows no number: its Size cell stays empty, never
    a finished "0 bytes", and the status pill shows no size for it. A junction or symbolic link inside is not followed.
  - Leaving a folder cancels the walks that are not on the way to the new one; a walk of a folder above the new one
    keeps going and brings the sizes the new view asks for. The window's thread never waits for a measurement (it only
    takes a lock held for table work; the longest call in the console check is about 1 ms).
- **Floating status pill:** bottom right of the content pane, over the files, only while something
  is selected or loading: "“report.pdf” selected (2.4 MB)", "3 items selected (5.1 MB)",
  "Loading…". It floats, so it has the popover shadow. A selected folder counts with its measured size; while any selected
  folder is still being measured the pill ends with "…" inside the brackets ("“src” selected (…)", "2 items selected
  (3.0 MB…)": the sum so far, then the dots). It is one line and never wider than the pane: a long name loses whole
  characters in the middle until the label fits, the words after the name never. A toast (CUI keeps them in the window's
  bottom-right corner) and the pill never cover each other: while any toast shows, the pill rises above the whole stack,
  also the stack opened by hovering it (GNOME Files keeps its toast and its floating status label apart the same way).
- **Loading:** a listing that has run 200 ms (a quicker one never flashes) shows placeholder shapes in the form of the view
  that will replace them: tiles in Grid, a header with its column titles and rows of bars in Details, short rows in
  columns in List. They are CUI's skeleton shapes in one group, so one shine runs across them; with animations off
  (Windows' setting) they stay still. The real items fade in over them in 120 ms. The pill keeps "Loading…". Frames are
  requested only while the shapes show, so an idle window draws none.
- **Empty folder:** a large muted folder icon and "Folder is Empty", centred.
- **Unreadable folder:** a large muted icon, "Unable to access “Name”" and the reason, and a "Try Again" button under it
  (refresh icon; it asks for the listing again, as F5 does). A name too long for the pane is cut in the middle. No other
  empty state has a button.
- **Sidebar width.** The line between the sidebar and the content takes a drag: a 6 px strip over it (3 px each side) with the
  resize cursor (`CUI_CURSOR_RESIZE_EW`); the line follows the pointer. The width is 180 to 400 px and is saved in the settings file
  (`view.txt`, third number of the `view-v2` line, which older builds ignore) and restored at start. A double click on the line makes it
  240 px again. The content pane keeps at least 440 px: in a window where the saved width would leave it less, the sidebar is drawn
  narrower (the window is 683 px wide at least when the sidebar shows, so 243 px of sidebar is always possible) and the saved
  width does not change; while dragging, the line stops where the content reaches 440 px. A press on the strip never starts a
  rubber band in the file view or drags the window. The narrow-window sheet uses the saved width, at most 85% of the window.
- **Narrow window (< 683 px, GNOME Files 47: max-width 682sp):** the sidebar slides out to the left over 150 ms (ease-out) while the
  content widens, and slides back in the same way when the window grows past 683 px (so a drag across the line shows a quick slide, not
  a one-frame jump). A crossing back during the slide turns round from where the sidebar is, over the part of the 150 ms that is left.
  A jump (Win+Left) starts from the width the content allows (440 px kept), so the content is never narrower than that on the way. The
  header keeps its wide form (sidebar menu button, Back and Forward) until the slide out has ended, and takes its wide form
  at the first frame of a slide in, so nothing jumps while the sidebar is still on screen. With Windows animations off it is at once.
  When it has gone, a sidebar button appears at the left of the
  content header and opens it as an overlay. Back, Forward and view options move from the header into a bottom bar
  (46 px, header colours): history on the left, the view-options button (view icon and chevron) on the right. Back and Forward are never in a menu.
- **Overlay and chrome micro-motion:** menus, popovers, modal dialogs, the narrow sidebar sheet, the Search header swap and the Why/Ghost floating bar and card share one cubic ease-out (`1 - (1 - t)^3`) entrance-only motion helper (`ui_motion.h`) with hard `cui_time` deadline snapping, zero idle redraws once settled, strict `scale = 1.0` so rounded corners never distort, and `0 ms` instant dismissal (closed or superseded overlay roots are discarded before paint so zero ghost pixels linger over file icons or swallow clicks).
  Interactive hit targets stay at their final settled coordinates from frame 1 (rebuilt from settled layout rects and clips for translated entrances). High-floor starting opacity (`0.72`, `0.75` for child cascades) prevents bright icons from muddying panel text on frame 1:
  - Main Menu, View Options and File Operations popover: **120 ms**, ±5 pt Y from anchor edge, `0.72 -> 1.0` opacity.
  - Right-click root menu, Rename/New Folder, What, Growth, Agent Picker and breadcrumb sibling-folder popovers: **115 ms**, ±4 pt Y, `0.72 -> 1.0` opacity.
  - Child cascade submenus (depth 1–5): **95 ms**, ±4 pt X in the opening direction, `0.75 -> 1.0` opacity.
  - Modal dialogs (Delete, Conflict, Empty Trash, Update, Crash Report): **135 ms**, panel `+6 -> 0 pt` Y preserving user drag and `0.72 -> 1.0` opacity, scrim `0.0 -> 1.0` opacity.
  - Narrow sidebar sheet (`< 683 px`): **150 ms**, slide from left edge at `1.0` opacity with scrim `0.0 -> 1.0`.
  - Search header swap (`pathbar` <-> `searchfield`): **100 ms**, `0 pt` in-place `0.45 -> 1.0` fade so caret, IME and window-drag geometry never jitter (settled on cold startup).
  - Why/Ghost floating bar and answer card: **130 ms**, `+6 -> 0 pt` Y rise, `0.72 -> 1.0` opacity on appearance and bar <-> card switches.
  Row hover, selection fill, keyboard cursor, drag-drop targets, slider drag and the existing 150 ms sidebar/grid/zoom motions and 120 ms view-mode fade stay untouched.
  Global reduced motion syncs Windows' `SPI_GETCLIENTAREAANIMATION` (including live `WM_SETTINGCHANGE`) and `DFM_TEST_ANIMATIONS=off` across CUI and app transitions so every motion snaps immediately; loading placeholders restore `!app_animations()` rather than clearing reduced motion.

## Behaviour (as in GNOME Files)

- Double click or Enter opens: a folder in place, a file with its default app.
- Alt+Left and Alt+Right go back and forward; Alt+Up goes to the parent; Alt+Home goes Home.
- The mouse's back and forward buttons (and the keyboard's browser keys) do the same, as in Explorer, wherever the
  pointer is in the window. Windows reports a press as `WM_XBUTTONUP` or as `WM_APPCOMMAND`; the window answers
  both with TRUE, and takes the browser keys' `WM_KEYDOWN` itself, so one press moves one step (a held key repeats,
  as in Explorer). With a dialog or the rename popover open the press is dropped; with any menu or popup open it
  closes that popup and goes no further, as in Explorer.
- History is Explorer's: every folder change (double click, sidebar, path bar, typed path, Alt+Up) is one step; the
  same folder again, in any letter case, is none; a new step after Back drops Forward; the first folder of a window
  has no Back.
- Ctrl+L types a path; Ctrl+F searches below the current folder; typing a letter in the view
  starts the search as well (only while the file view has the keyboard: not in the path field, the
  rename or new-folder popover, the search field or an open menu); Esc ends it and returns to the folder.
  Opening search again restores keyboard focus to its field, including after visiting special places.
  The search field takes the place of the path bar; the search runs 0.25 s after the last key, below
  the folder, at most 10,000 results. Results list in the grid or the list; the list adds a Location
  column with the folder of the result relative to the searched folder. No match shows "No Results
  Found". While the search runs, a spinner shows it: CUI's ring, 18 px beside the field, and in the empty view a radar sweep
  (CUI's dither spinner, 32 px, accent colour); a spinner asks for frames only while it is on screen. Results open and take the item menu, with Open Item Location.
  Moving a result to Trash keeps the query open and removes missing results. Undo restores the
  file and refreshes the same search; Esc returns to a refreshed folder listing.
- The File Operations button in the header exists only while a file job runs and for a moment after the last one ends.
  While jobs run it is the progress ring (accent arc over a border track, 36 px, clickable: the popover lists each job with its
  own progress and Cancel). When the last job ends, CUI's status spinner takes its place in the same 36 px: a check in the
  success colour, or a cross in the danger colour when any job failed, holds for CUI's default moment (about 2.4 s) and dissolves
  away; then the button is gone as before. A cancelled job gives no mark of its own: when the jobs that ended include a finished one the check shows, and when every
  one was cancelled nothing shows. The mark shows only when the ring was on screen for at least 1 s; a job that ends sooner (a
  rename, a new folder, a small copy) ends with no mark. Windows animations off show the mark at once, and it goes at once after the same hold. It asks for frames only while it shows.
- Ctrl+1 grid, Ctrl+2 list; Ctrl+H hidden files; F5 reload; Ctrl+A select all.
- **Live folder:** the open folder follows the disk, as in GNOME Files and Explorer: a file or folder another program adds,
  removes, renames or changes shows up without F5. Only the open folder is watched (not its subfolders; not search,
  Recent, Starred or Trash), on local, removable and network drives. A burst of changes is read once: about 200 ms after
  the last change, and at most about every 500 ms while it goes on. The new listing is quiet: no loading pill, no
  placeholders, no fade of the whole view; new items fade in as items do when a copy brings them, removed items go. The
  selection (by name), the keyboard focus, the scroll, an open rename field and an open menu stay as they are. The growth of
  a file this program is copying does not ask for a new listing, and neither does a subfolder's own modified time moving because something inside it changed (the Modified cell of a subfolder shows the time it had when the folder was read). With nothing changing in the folder there is no timer
  and no CPU use (below 0.1 % of one core, also while other folders on the drive change). The watch never holds a USB
  drive: it lets go of the folder when Windows asks to remove the drive and when Eject Drive is pressed (a refused eject
  watches the folder again), and when the folder is left. When the open folder is deleted, or its drive goes (also after
  an eject through Windows), the page for a folder that cannot be read shows, as after F5. If Windows loses some changes in a very large burst, the folder is listed again and stays watched. Folder sizes keep their own rule (above).
- F2 renames in a small popover under the item ("Rename" field and button); Ctrl+Shift+N makes a
  folder through a popover ("New Folder" name field and Create).
- Ctrl+C, Ctrl+X, Ctrl+V copy, cut and paste through the Windows clipboard, so files move between
  this app and Explorer both ways.
- Delete moves to the Recycle Bin and shows a toast "“name” moved to Trash" with Undo.
  Shift+Delete deletes for ever after a confirm dialog.
- Right click on an item: Open, Open With…, Cut, Copy, Rename, AI, Move to Trash, Star, Copy Path,
  More Options, Properties. Folders also offer Add to Sidebar. On the background: New Folder, Paste,
  Select All, Open in Terminal, More Options, Properties. More Options opens the installed Windows
  shell extensions, including 7-Zip, Send to, and (on a folder background) New. Standard commands
  already provided by Dio are removed only from root leaf entries; submenu contents retain their original commands.
  More Options is available in real folders and on one real item in Recent, Starred or search, and hidden in Trash,
  Just Made and Other Locations. Shift + right click opens these extensions directly with extended commands,
  selecting an unselected item first in Grid, List, Details and Tree.
  AI and shell extensions share Halo cascading menus, with a 120 ms hover dwell and 250 ms diagonal grace.
  Arrows skip disabled rows; Right or Enter opens a submenu, Left or Esc returns one level.
  Menus scroll vertically, ellipsize long shaped Persian labels, flip at the window edge and retain a reachable
  parent edge at 360x280. Children continue in the flipped direction while there is room. A stationary leaf hover
  closes its child after the dwell/grace delay. At most five child levels open; further submenu containers remain disabled.
  Checked, radio, default and disabled states and shell icons follow the theme. Each shell menu reserves a shared
  icon column only when one of its rows has an icon. A pending request shows Loading…; an empty or failed request
  leaves a quiet disabled status row. Named disabled commands keep their labels. An initially empty dynamic child retries once.
  Extension enumeration never blocks the window. An invoked extension can continue after Dio closes;
  another right click remains available while its dialog is open. ZIP results arrive through the live folder watch.
  After the cascade closes, the window draws zero idle frames and the shell helper uses zero CPU ticks.
  The smoke check measures whole-process CPU below 0.5% of one core over five seconds, allowing the existing
  background file watcher its quantized 15.625 ms tick; it runs before the separate 30-second Trash refresh.
  A Windows shortcut (.lnk) that is the only item selected also has Open File Location, right after Open With…
  (also in search results, Recent and Starred): it opens the folder that holds what the shortcut points to, in the
  same window as one history step, with that item selected and scrolled into view (a folder target opens its parent
  with the folder selected; a drive or share root opens itself). The shortcut file is only read, never resolved or
  rewritten, and both the read and the check that the target exists run on worker threads, so an offline network
  target never makes the window wait for the lookup. A target that is gone or unreachable shows the toast "Can't find the
  item this shortcut points to." and nothing else. An answer that arrives after the window left that listing (also away and back) or changed the search is dropped, and the selection waits for the listing it was made for only. A shortcut with no file path (a Store app, a Control Panel item)
  does not show the item.
  The menu opens at the pointer with its own width (as narrow in the list view and in an empty
  folder as in the grid), from any right click in the content pane, also below the last grid row.
  List rows claim right clicks using their own clipped row rectangle, including clicks on cells.
  While it is open it has Up, Down, Enter and Esc; the file view and the search field do not.
- Ctrl+Z right after a delete undoes it like the toast's Undo button.
  Star/Unstar in the item menu, or the star in a list row, saves the item in Starred
  across app restarts. The list lives under the current user's AppData.
  The rename and new-folder popovers open centred just below the selected item's row.
- Recent lists recently opened items. Recent and Starred show each item's location
  and offer Open Item Location in the item menu.
- Just Made (sidebar row under Recent, sparkle icon, a count badge of the groups, up to 99) lists the files that were created on the
  fixed drives while the app runs, in the last 24 hours, grouped by the folder they landed in: Folder, Location, Files, Size
  and Started columns, newest first. Location gets room ahead of long Folder names and shows the start and end of the path
  when it has to shorten the middle. Hover over a shortened path to see it in the tooltip. A group is the files of one folder
  with at most 10 minutes between two of them. Groups of sibling folders written within 30 seconds of each other, and a subfolder inside a group's folder, join
  the folder above (never a drive's top or the profile folder), so three worktrees that a build fills show as one group.
  Windows, Program Files, Program Files (x86), ProgramData, Recovery and $WinREAgent at a drive's top, and
  AppData, $Recycle.Bin, System Volume Information and `.git` stay excluded, as do the user's TEMP/TMP,
  profile dot folders and this program's copy-temporary files. All other folders start watched, regardless of name.
  A folder that produces 128 arrival/rename events within ten seconds is paused too.
  A paused folder stops creating records and metadata work. Shared recursive notifications stay armed to cover neighbours;
  pausing does not allocate sibling subscriptions. After ninety minutes a ten-second probe checks its present activity.
  A quiet folder returns; a busy one waits another ninety minutes. Files from a pause or probe are not imported.
  Existing listed files are retained. Ordinary watched neighbours continue to report new files. A file created and
  deleted within a moment never shows. The bar says how many groups there are and has Move to Trash for the selected groups
  (Delete does the same): their new files, only those, go to the Recycle Bin with a toast and Undo; Undo puts the files back,
  and they show again as a new group. Double click opens the group's folder. It stays empty after a restart (it only knows
  what happened while the app ran); "Some changes were missed" appears when Windows dropped events on a very busy tree, and
  60,000 files are tracked at most. Sizes of a file that is still growing lag by a few seconds (no write events are watched).
  The cost budget: at most 0.1% of one core while nothing is written and 0.15% while a real build writes, including retries and probes, a window that answers within
  50 ms during 2,000 new files, at most 25 MB more memory for 60,000 files.
- Trash shows the Recycle Bin with Original Location and Date Deleted columns.
  Its bar shows an item count, Restore for the selection and Empty Trash.
  Empty Trash and Delete Permanently require confirmation.
- Other Locations lists drives with a CUI pattern meter of the used space (one part, "Used", in the accent, danger
  above 90% used; no legend). Its readout sits on the name line: used/total in the unit of the drive's total (TB from
  1 TB, GB from 1 GB, else MB; on hover the used size and share). The name gives way to it with an ellipsis. A drive
  with a meter is 64 px tall. Clicking a row, the meter included, opens the drive.
- A file that is still being copied into the shown folder is listed under its final name, dimmed, with
  "Copying..." in the size column (list) and no thumbnail. The copy writes to a hidden temporary name
  `.<name>.dfm-copy-<pid>-<n>.tmp`; the listing shows such a file only while the copying process is alive and
  is this program, and hides it as soon as the real file exists. The folder never reads "Only hidden items are
  here" for it. Open, copy and trash skip it. The shown folder (the paste folder or one inside it) relists on
  its own when a copy or move starts a file, shortly after, once more after a conflict question is answered,
  and when the job ends. The selection, cursor and anchor are read when the new listing replaces the old one
  and kept by name (sorted, binary search); scroll stays. A file name longer than 200 UTF-16 units is copied
  under a temp name without it, so such a file is not shown while it copies (a deliberate limit).
- Main menu, **Use as Default File Manager** (check mark when on, like Show Hidden Files): makes this app the file
  manager Windows opens for folders, for the current user only, with no administrator rights. Folders opened
  by other programs and Win+E open here at the right place: a folder, a drive, This PC, Trash, Recent, Home (Win+E),
  a `shell:` place that is a real folder (for example `shell:Downloads`) and `explorer /select,<file>`
  (the folder opens with the file selected). Anything it cannot show (Control Panel, `ms-settings:`, a missing
  folder, an unknown `shell:` or `::{CLSID}` place) goes to Windows Explorer, once per 2 seconds at most so a
  place can never loop. Turning it off puts back every value that was there before, exactly. If the app's file is
  deleted, the next folder open restores Explorer's keys and hands the request to Explorer.
  Win+E and other programs start a copy of the app, the launcher (`%LOCALAPPDATA%\dio-file-manager`). Only the
  registered app, the exe whose full path is the saved App path (compared after normalising the path), keeps it
  current: at each start it compares the launcher byte by byte (not only the size) beside the window, and replaces it
  through a staged replacement when it differs, and it also adds a missing open verb. If a resident on another
  desktop prevents replacement, the old launcher stays at its registered path and a later start can retry. Any other copy (a test build, a
  worktree build, a moved exe) leaves the launcher and the keys alone; turning the switch on from that copy
  registers it. Its start-up cost on the UI thread is about 0.1 ms.
  Win+E is registered on both verbs of Windows' Win+E class, `opennewwindow` and `open` (Windows' own copy sends
  `open`, the verb of a launch without a verb, to Explorer). That is not enough on Windows 11 build 26300:
  Explorer's shell handles Win+E itself and never runs the class's verb, also with window preloading off. So
  the switch also starts a small copy of this exe that runs all the time (below).
  **Win+E process.** Turning the switch on writes three things and starts one process; turning it off puts the
  values back at once, and the process follows at the next Explorer restart (the bridge below).
  - `DisabledHotkeys` (`HKCU\...\Explorer\Advanced`) gains the letter E: Explorer then leaves Win+E alone. The old
    value, its type or its absence is saved once under the record and put back exactly; a record that exists is
    never replaced. Explorer reads this value only when it starts.
  - A Run entry, `Dio File Manager`, starts `"<launcher>" --resident` at every sign-in.
  - The process (`src/resident.c`, same exe, run from the launcher path) has one hidden top-level window, no CUI
    and no COM. It calls `RegisterHotKey(Win+E)`. Explorer holds Win+E until it restarts, so the call is refused
    (error 1409) at first; the process tries again whenever Explorer says it restarted (the `TaskbarCreated`
    message), and at sign-in the first try works. `WM_HOTKEY` starts the registered app with the launcher's own
    arguments, so the window is the one a Win+E verb would have opened.
  - The app never restarts Explorer. Explorer reads `DisabledHotkeys` only when it starts, so after turning the
    switch on Win+E changes owner when Explorer restarts or the user signs in again (the turn-on notice says so).
    The same holds in reverse, and that is why turning off does not end the process.
  - **The bridge (turn-off, or the app gone).** When the process holds Win+E and the switch is turned off, Explorer
    may have started with E in `DisabledHotkeys` and so skips Win+E until its next start. The process therefore
    stays on and only changes its job: `WM_HOTKEY` opens Windows Explorer's own window in Home (each press, no loop
    guard), and when the Explorer that ran at turn-off ends (the process waits on it, so idle CPU stays 0) it
    releases the hotkey and ends, before the new Explorer starts: the new one registers its hotkeys while it
    starts, before it says `TaskbarCreated`, and does not try again, so letting go at `TaskbarCreated` would leave
    Win+E with nobody. `TaskbarCreated` alone proves nothing (it is also sent when the display scale changes); a
    bridge that found no Explorer at turn-off watches the one the first `TaskbarCreated` names. A sign-out ends it
    too, and the Run entry is gone, so nothing starts it again.
    The app tells the process through a window message (`resident_release`); a process that never got the hotkey
    (Explorer still owns Win+E) just ends. The same bridge starts when the process finds the app gone: the keys go
    back, this press opens Explorer's window, and it ends with the Explorer that ran then; when a shell command cannot be
    put back it keeps running and tries again at the next press. Restoring DisabledHotkeys and removing the Run
    entry is still attempted when a folder command cannot be restored. Turning the switch on again
    replaces a bridge by a fresh process (`resident_end_bridge`).
  - **Explicit Win+E recovery.** An ordinary turn-off leaves DisabledHotkeys untouched when its saved value is
    missing. With the switch off and no resident running, `--default-fm reset-wine` removes E and e from the
    value, preserving other letters and its registry type. Explorer reads the change at its next start.
  - **The launcher after a turn-off.** With no process the launcher is deleted at once. A bridge runs from it, so
    the delete waits for the bridge to exit. If sign-out stops the bridge first, a `RunOnce` entry
    (`Dio File Manager launcher cleanup`) starts `"<launcher>" --cleanup-launcher` at the next sign-in.
    The launcher exits before drawing a window. It removes its copy while the switch is off and the resident
    has exited, even if the user already removed the main app. If the launcher differs from the app that turns
    the switch off, the entry uses that app because it knows the cleanup command. Keep that app until sign-in.
    Turning the switch on removes the cleanup entry.
  - An install or launcher sync while the process runs from the launcher: the registered app notices the launcher
    differs and stages the new build before touching the resident. If replacement requires stopping the local
    process, it starts again from whichever launcher is in place after the attempt. An install made before this existed gets the keys and the
    process at the first start behind the same registered-app gate.
  - Budgets, each a check in `tests/use/default_fm_smoke.py` (24): process working set at most 5 MB (measured
    about 2 MB); idle CPU 0 (`cpu_budget.py --max 0`, five 30-second windows all pass); a Win+E (posted
    `WM_HOTKEY`) shows the window at most 50 ms later than a plain launcher start (measured 36 ms against 56 ms:
    it saves the launcher's own start); exe at most 10,240 bytes larger than before (measured +6,656). The
    start-time budget did not exist before this change.
  - In a check the process takes Win+Ctrl+Alt+Shift+F23 instead: Win+E belongs to the user's Explorer on every
    desktop of the session, so a private test desktop cannot hold it.
  - **Show in folder.** A program's "Show in folder" or "Reveal in File Explorer" never runs the registered command:
    Electron apps and VS Code call `SHOpenFolderAndSelectItems`, which Explorer answers itself, and T3 Code starts
    `explorer.exe /select,<file>` directly. Both open Explorer's own window. While the switch is on, the Win+E
    process watches for new Explorer windows (`SetWinEventHook`, `EVENT_OBJECT_SHOW`, class `CabinetWClass`, out of
    context: nothing is loaded into Explorer) and starts the app with `--take-window <hwnd>` for each one. The app
    reads the window's folder and first selected item through the shell's window list (`IShellWindows`), waiting up
    to 3 s for the window to be listed and then up to 0.4 s for a selection, closes the window (`WM_CLOSE`) and opens
    the same folder with that item selected. A window on a place that is not a folder on disk (Home, This PC,
    Control Panel) stays in Explorer. File Explorer Interceptor (github.com/abdonkov/FileExplorerInterceptor) works the
    same way. Explorer's window shows for a moment before it closes. A reveal of a
    folder that already has an Explorer window reuses that window and stays in Explorer. After a turn-off nothing is
    watched. In a check the process watches the class `DioTestCabinetWClass` only, so it never touches the owner's
    Explorer windows.
- Paste onto a name that exists asks: Replace, Skip or Keep Both, with "Apply to all".
- Drag and drop (`src/ui_dnd.c`):
  - Out: a press on an item's icon or name that moves past the system drag distance drags the selection; a press on an
    unselected item selects only it first. The drag carries `CF_HDROP` with every path and "Preferred DropEffect"
    (copy), the same two blocks Copy puts on the clipboard, so a browser's upload area, Explorer or another folder window
    takes the files. The drag image is the first item's icon, with a round count on its corner for several. A press on a
    blank part of an item (the selection box's area, see above) never drags.
  - In: the window takes drops from every program, itself and its other windows included. What is under the pointer
    decides the target, and it shows the same hover as a click would: a folder item, a sidebar place, added folder or drive row (a missing, dimmed added folder takes no drop), Trash,
    or else the open folder's blank part. Recent, Starred, a search, Other Locations and a folder that is still loading
    take no drop; neither does a window with a dialog open. A drop whose path cannot be read is refused whole, never with an item
    missing. When the pointer leaves a folder for blank space, the open folder takes the drop.
  - Effect, as in Explorer: the same drive moves, another drive copies, Shift forces a move, Ctrl a copy, both together are
    refused; a Shift or Ctrl that the source does not allow is refused too, and only without a key does a source that offers one effect
    get that one. Dropping on Trash moves to the Recycle Bin. A folder dropped into itself or into one of its own folders is
    refused, and so is a move into the folder every item already sits in; a refused target shows no hover.
  - Every drop is an ordinary file job (the progress and the name conflict dialog with Replace, Skip and Keep Both).
    A move drop leaves the clipboard alone. Dropping while a job runs adds another job.
  - Dragging near the top or bottom edge of the list or grid (the left or right edge in List) scrolls it, up to 720 px a
    second.

## Blink Compare

The job: see exactly what changed between two versions of a picture (a texture, a render, a screenshot). Select exactly two
pictures and choose "Compare Pictures" in the right-click menu (after Open With; the row appears only for two pictures, so
never for one, three, a folder, an SVG or a picture and a text file).

- The content pane becomes the compare view; the sidebar and the header stay. A is the older file (by modified time) and B the
  newer. Each name shows above its side with its pixel size, file size and time; below the stage a line says how much larger or
  smaller B is and how much later. When the pixel sizes differ, a warning-coloured note says each picture is fitted to the pane.
- The stage (the focal element) shows the two pictures on top of each other, each fitted to the pane. A divider with a round
  handle wipes from A (left) to B (right): press or drag anywhere on the stage, Left and Right move it 2 % (Shift 10 %), Home
  shows B alone, End shows A alone. An A or B label sits in a corner of each side and goes while its side is less than 100 px wide.
- Holding Space shows B alone for as long as the key is down; releasing it goes back. The Blink button flips A and B every
  0.5 s until Split, a key or a drag takes over. Pictures with transparency sit on a checkerboard.
- Esc or the Close button closes it and the selection stays as it was. Going anywhere else (a folder, search, a place) closes it.
  While it is open it owns the keyboard: Delete, Ctrl+A and typed letters do nothing to the files behind it.
- Windows' own decoder (WIC) reads each picture on a worker thread, scaled to the pixels the stage shows (never more than 4096 on
  an edge, never scaled up), so the window answers the whole time. The stage growing makes it read again after 250 ms.
  A picture Windows cannot read (a format without an installed codec) shows "Windows can't read “name” as a picture."
- Limits: no zoom, so a single changed pixel of an 8K picture is not visible at the pane's size (the picture is shown fitted);
  only the first frame of a GIF or TIFF; EXIF rotation is not applied; PSD is not a picture here.

Budgets, each a check in `tests/use/compare_smoke.py` that fails over it (release build, 1080x720 window, two 7680x4320 PNGs):

| What | Budget | Measured |
|---|---|---|
| Executable size added | at most 30,000 bytes | 11,776 bytes |
| Working set with both open, steady | at most 20 MB over the app before opening them | 13 to 14 MB over (118 to 123 MB; the app itself is 105 to 110 MB in the same window, in a run of the same exe) |
| Working set, peak | at most 35 MB over | 19 to 20 MB over |
| Working set after closing | at most 20 MB over before | 18 MB over |
| Both pictures shown after the menu choice | under 4 s | 0.4 s |
| Longest message delay of the window while they decode | under 50 ms | 10 to 25 ms |
| Space pressed to B drawn (end of the frame that draws B) | at most 50 ms | under 1 ms |
| Idle with it open and nothing moving | no frames drawn | 0 frames in 2 s |
| Blink running | one frame per flip, each build under 8 ms | 5 frames in 2 s, slowest 0.2 ms |

The Space delay is read at the end of the frame's drawing; the display adds at most one refresh after it.

## Agent names (Ghost names)

Omid's words (2026-11-17): «۸ و ۱۹ هم جالبه برای تغییر اسم فایلها. به اونی نیاز داریم که کاربر کار دستی کمتری انجام بده.» and
«یه بار، هر جا خواستم عوض کنم». The file manager uses a coding agent that is already installed (Claude Code, Codex, Gemini CLI,
Ollama); it ships none and asks for no key.

- **Picking once.** The first time the feature is used and no agent is chosen, a popover opens from the chip of the bar (nothing
  else appears first). It lists the agents found on this PC, each with its models; one that is not installed shows where to get
  it. The choice (agent and model) is kept in `%APPDATA%\dio-file-manager\agent.txt` and never asked again. The chip on the bar
  ("Claude Code · Haiku") opens the same popover any time to change it. With no agent installed the bar says so and shows the
  download links; nothing else changes.
- **Asking.** Select files (with none selected nothing happens; folders are skipped) and press Ctrl+Shift+R or use "AI > Suggest names" in the item menu. The agent
  may only read: Claude Code gets `-p --tools Read --permission-mode dontAsk --disable-slash-commands --strict-mcp-config --safe-mode` (no hooks, plugins or servers of the user's own setup),
  Codex a read-only sandbox that ignores its config file (so none of its MCP servers), Gemini plan mode. Text files send their first 1,500 bytes; pictures and PDFs are opened by the
  agent itself. A run stops after 3 minutes. The window never waits for it (a job on its own thread; the prompt is written
  from a second thread so neither pipe can stall).
- **The bar.** One floating bar at the bottom left, the only focal element: sparkle, a status ("Reading 12 files…" or "12 names
  suggested"), the chip, then Cancel while it runs or Accept all (primary) with Tab, and Drop with Esc. A press on the bar is
  the bar's (never a selection box or a cleared selection).
- **Ghosts.** The better name shows grey under (grid) or beside (list) the real name, which stays. Persian names start with a
  left-to-right mark so the extension stays on the right. A suggestion equal to the old name is dropped.
- **Accepting.** Tab (taken in the window procedure, because CUI turns every Tab into a focus move) or the button renames all
  at once as one undoable batch; a toast "N files renamed · Undo" (Ctrl+Z) puts every old name back. Esc or Drop forgets the
  suggestions; leaving the folder or starting a search does too. A file that was replaced after the suggestion (another file index, time or size) is skipped, also by Undo.
- **Short names.** Omid (2026-11-17): «خیلی اسم‌های طولانی پیشنهاد میده. اسم فایل‌ها معمولاً نباید از چند کلمه بیشتر باشه و هرچی
  کوتاهتر هم باشه بهتره.» The request asks for one to three words (four at most), no dates, numbers or filler unless the content
  needs them. The app also enforces it, whatever the agent answers: a name keeps at most four words (split at spaces, hyphens and
  underscores) and 40 characters before the extension, cut at a word end; one long word with no separator is cut at 40 characters.
- **Safe names.** Every answer is cleaned: only the leaf, the characters Windows refuses replaced, device names avoided,
  trailing dots and spaces cut, direction controls (U+202A–202E, U+2066–2069) dropped, the extension of the old name kept, and a number added before the extension when the name exists or another suggestion takes it. Nothing is
  ever overwritten. A broken or empty answer shows a toast and changes nothing.
- **F2.** On a file with a machine-made name (IMG_4821.jpg, Screenshot 2026-11-17 093012.png, a8f3c2e1.pdf, Untitled,
  download (3).pdf) F2 also asks the agent for one name and shows it as a grey line under the field with "Tab"; Tab fills it.
  A normal name (report-final.docx) never asks. F2 never opens the picker.
- **Cost.** Before the first AI menu or command (including F2), no AI settings are read, agents detected, offers timed or jobs started. Test snapshots do not activate AI. CPU stays at 0.0 to 0.1 % of one core with suggestions on screen and while a run
  goes. The window wakes at the timeout or when the job posts completion. The big state sits in zero-filled memory so it is
  not in the exe
  file; the feature added 29.7 KB to the exe (agent.c and ui_ghost.c code, 21 KB of it).

## What is this

Row 5, [issue #9](https://github.com/omid3098/dio-file-manager/issues/9), replaces About lines (#5, stopped). Right-click one file or folder and choose **AI > What is this**. Only this explicit request runs the chosen agent. A small popover beside the item first says "Reading this item…", then shows one or two short sentences explaining what it is and what it is for. Esc or a click elsewhere closes it and cancels a pending run. Changing the selection or folder also drops it. There are no persistent descriptions, automatic offers, About settings, or lines under names; old About storage is left untouched and never read.

The same agent choice and picker serve this feature. Evidence gathering is shared with Why: metadata, a bounded folder listing and a text snippet. File contents and names are untrusted; the agent may only read. Errors stay in the popover in plain words. Names and answers wrap, including Persian; the surface follows the app's light or dark theme and fits narrow windows.

[Issue #10](https://github.com/omid3098/dio-file-manager/issues/10): all agent features in the right-click menu live in the **AI** submenu: Suggest names, What is this, and Why is this here? The existing keyboard shortcuts, F2 suggestion, offers, bar and agent chip are unchanged.

## Why is this here

Omid (2026-11-17): «این ایدهٔ جالبیه واسه وقتی که فضای دیسک کم باشه». Select one file or folder you do not know; the agent chosen for Ghost names (the same single choice, the same chip and picker) says what made it, whether anything still uses it, and whether it is safe to trash.

- **Asking.** The `?` key, "AI > Why is this here?" in the item menu, or the offer: after AI has first been used in this app session and the selection rests on one item for 4 seconds the bar shows "Why is this here?" with the chip and "Don't offer" (turns the offer off for good; kept as `why_offer=0` in `agent.txt`; the key and menu still work). The offer is also there in the disk tree (Ctrl+3), where the selection is the same.
- **The prompt** carries what the app reads itself (date, size, the first 40 entries inside a folder, up to 30 entries in its parent with the selected item first and same-stem neighbours next, the start of a text file) and tells the agent to read only; the agent never deletes, moves or changes anything. Archives and binaries are judged from metadata and neighbours, not opened with Read. The answer explains the item, never the agent's read or listing failures. Disposable outputs with no runtime role may be Safe to trash; a matching folder name alone does not establish a complete extracted copy. Check first names a concrete unresolved dependency or risk of losing unique content; source/tests still referenced by the build are Keep it.
- **The answer** is a card in the place of the bar: the verdict first and largest (Safe to trash green, Check first amber, Keep it red), then "Made by" and "Still used", one sentence each. "Move to Trash" is there for the first two (the app's own Trash move with its Undo toast) and Done. An unknown verdict reads as Check first, never Safe. A new selection or Esc closes the card and stops a run.
- **Budgets** (checks in `tests/use/why_smoke.py`): exe growth at most 20,000 bytes and the exe under 819,200; idle CPU under 0.1 % of one core with the offer, a run and the card; the window answers in under 50 ms while a run goes; working set growth at most 10 MB.

## Colours (Halo, from `tokens.json`)

| Role | Light | Dark | CUI token |
|---|---|---|---|
| Sidebar (page) `bg` | #EDF0F8 | #060810 | BACKGROUND |
| Content pane `bg-elevated` | #F7F8FC | #10131C | SURFACE |
| Fields, popovers `bg-overlay` | #FFFFFF | #171B27 | SURFACE_RAISED |
| Text `fg` | #0E1424 | #EEF1FA | FOREGROUND |
| Secondary `fg-muted` | #4A5570 | #B1B8CF | TEXT_SECONDARY |
| Hints `fg-subtle` | #7A849C | #767E9C | TEXT_MUTED |
| Hairline `line` | #0F172A at 9% | #FFFFFF at 9% | BORDER_SUBTLE, BORDER |
| Control edge `line-strong` | #0F172A at 16% | #FFFFFF at 16% | BORDER_STRONG |
| Hover | fg at 6% | fg at 6% | HOVER |
| Selected | Accent at 16% over content | Accent at 26% over content | ACTIVE |
| Accent | #5B63E6 | #8AB4FF | ACCENT |
| Text on accent | #FFFFFF | #0A0D1A | ACCENT_FOREGROUND |
| Success, warn, danger, live | #0D9488, #D97706, #E11D48, #0284C7 | #5EEAD4, #FBBF24, #FC909E, #7DD3FC | SUCCESS, WARNING, DANGER, INFO |

The app follows the system's light or dark setting by default; the main menu can pin one.
Radii: controls 10, menus and popovers 14, dialogs 20.

## Icon contrast

File-type icons in the list and Details views (below 40 px) are drawn as a 1.25 px outline plus a solid fold,
in an ink mixed from the icon's colour toward the text colour until it reaches 4.5:1 against the page, row,
raised and selected backgrounds (`ui_icon_ink`). `view_smoke.py` case 8 measures it in both themes.

## Type

Dio's interface font is Segoe UI Variable Text. Load it from `C:\Windows\Fonts` at run time
(no bytes in the exe); keep CUI's embedded Inter as the fallback when it cannot be loaded.
Persian and Arabic file names need CUI's `CUI_TEXT_SHAPING` and a font with those letters:
Vazirmatn when it is installed (Dio's Persian font), else Segoe UI. Body text 14 px.

## Disk tree

Omid's idea (2026-11-17): a treemap in the file manager, like tobi/disktree, where any folder shows what share of it each
file or folder takes, and the view goes down level by level to the disk. Open it with Ctrl+3 or the third toggle (Grid, List,
Disk Tree) in the view-options menu; Ctrl+1 and Ctrl+2, the other two toggles and the size slider leave it. It is a view of the
open folder, not a mode kept across a restart, and it is off in Recent, Trash, search results and other places. It is a toggle
and not a menu row because the menu popup holds 420 px and one more row made it scroll over the size slider.

What it shows. The folder's children as a squarified treemap (`src/treemap.c`: areas in the ratio of the sizes, no overlap,
tested alone in `tests/test_treemap.c`; `src/ui_tree.c`: the view). A folder is a block with its name, share and size in the
header, and its biggest children are drawn inside it, one level deep. Files are colored by kind. On a drive root a hatched
"Free space" block and a "System and unreadable" block make the areas add up to the drive, with a line above ("184.9 GB of
238.2 GB used"). Many small items become one "N small items" block. A click selects a first-level rectangle (arrow keys, F2,
the context menu and Delete work as in the list); Enter or a double click goes in, Back comes out, so the tree goes down to
the disk one folder at a time. Sizes come from the folder-size engine, so they arrive while it measures and the blocks grow in.

Limits. Sizes are logical sizes, not size on disk. Only first-level rectangles can be selected; nested ones are context.
A folder of about 100,000 similar small files shows one small-items block. A very thin leftover rectangle is a real
proportion but can look like a scrollbar. Hidden files count only while Ctrl+H shows them, as in the list. OneDrive check:
`C:\Users\Omid\OneDrive` holds one file and no online-only placeholder, so nothing special is done for cloud files.

Budgets, each checked by `tests/use/tree_budget.py` on real folders (a user folder, `C:\`): the window answers every message
in under 50 ms while measuring (measured 14 to 33 ms; one run showed 115 ms and four later runs did not repeat it); idle CPU
below 0.1 % of one core once the engine is quiet (0.0 to 0.08 %); the first rectangles in under a second (0.3 s); exe 670,720
bytes. Working set: a user folder peaks at 149 MB, a 100,000-file folder at 116 MB, `C:\` at 181 to 185 MB. The last is over
the 175 MB figure above, but the Details view of `C:\` on a build without the tree peaks at 185 to 187 MB: the excess is the
folder-size engine's cache and older than the tree (followed up). Folders the cache dropped are measured again when the tree
asks for them, which on `C:\` can end up to 22 s after the first sizes.

## What grew

Omid's idea S21 (mock `docs/ideas/2026-11-17/S21/`): C: is small and fills up, so the drive's usage bar in the sidebar says how much was
added this week, and one click says which folders hold it.

What he sees. On a fixed drive with 100 MB or more of growth the row gets a small "+18.4 GB" chip at its right end and a lighter
part at the end of the usage bar (danger colour above 90 % used, as the bar). A click on the chip or on the lighter part opens a
popover: the total in large type, one line under it ("since Nov 10"), up to 6 folders with their growth and a thin bar in
proportion, and one quiet line "Also shrank: <folder> -X GB". A folder holds only its own growth (its measured subfolders are
listed on their own), so nothing is counted twice; "Other folders on C:" is the rest. A click on a folder opens it and closes the
popover; Esc closes it. Tooltip of the chip: "18.4 GB more than on Nov 10". A drive with less growth, no qualifying total yet, or a
removable or network drive shows nothing at all (no "not yet" text).

Day one. Growth against last week needs a snapshot a week old, so until then the figure is "new files in the last 7 days" (files
created in the last 7 days, counted by the first scan), and nothing else about the week to come. After 6 days the figure is the size now less the size in the newest snapshot that is 6 days old or more.

During that first scan the chip says "so far" and counts only files from completed directory listings. Its popover also says
the count is still partial. The finished snapshot replaces it. In a narrow sidebar the chip shortens "so far" to an ellipsis;
if the drive's full name still cannot fit beside it, the name becomes its drive letter, so the drive remains identifiable.

How. `src/growth.c`: up to three below-normal-priority workers walk fixed drives in parallel with the folder-size
engine's directory reader (`fsz_read`, which also adds up the bytes of files created since a time; the engine has no second walker).
The first scan publishes a partial total at most once every 3 s when completed listings add enough bytes; completed snapshots
keep their existing format and counting. Scanning starts 6 s after the window and walks a drive whose newest snapshot is 18 hours old or more (or missing), and looks again every
6 hours, so a download made yesterday shows today. Of three snapshots in a row the middle one is dropped when the outer two are under 2 days apart, so the one 6 days old is kept. It keeps the folders of 256 MB or more (400 at most, the largest) with their size and new-file bytes, at most 5 snapshots
a drive and none older than 40 days, in `%APPDATA%\dio-file-manager\growth.txt` (text, never in the user's folders, at most 512 KB).
`src/ui_growth.c`: the chip, the lighter part and the popover; the window reads the totals once a frame (a lock and a few
additions). Not in this version: a Week/Month switch and selecting the new files after opening a row (steps 3 and 5 of the mock).
Keyboard: the popover's rows are buttons (Tab, Enter) and Esc closes it; the chip itself is not reachable by Tab.

Budgets, each a check that fails over it (`tests/use/growth_budget.py`, a scan of `E:\w`, with the same exe built without this
feature as the baseline): exe at most 30,000 bytes larger (20,480: 712,192 against 691,712) and under 819,200; every window message
answered in under 50 ms during the scan (15 to 50 ms measured); peak working set at most the baseline's plus 20 MB (it was below
it); idle CPU below 0.1 % of one core after the scan (0.08 %); `growth.txt` at most 512 KB (25 KB for `E:\w`). The scan of `E:\w` takes
about 160 s at below-normal priority.

Installed real-drive check, 2026-11-18: a hash-identical copy of local main `be94a50`, installed at 02:56:40 +01:00, ran on a
hidden desktop with isolated settings and snapshot storage. These are first-scan new-file totals, not a comparison with last week.

| Drive | New-file bytes | First chip | Finished chip | Snapshot observed |
| --- | ---: | ---: | ---: | ---: |
| C: | 38,768,844,913 | 9.547 s | 404.641 s | 404.700 s |
| D: | 0 | Hidden below the 100 MiB threshold | Hidden | 8.306 s |
| E: | 73,482,064,063 | 10.188 s | 113.922 s | 114.026 s |

C: passed the 600 s first-chip limit. The slowest sampled window answer was 3.950 ms against the 50 ms limit, with no timeouts.
Peak working set was 173.668 MiB; this run had no matching baseline memory measurement. Idle CPU failed: 0.859% of one core over
20 s, and all five 30 s windows exceeded the unchanged 0.1% limit (0.937%, 0.572%, 0.517%, 2.237%, 0.831%). This is not an overall
budget pass. The installed-copy capture shows readable C: and E: names and chips and the open C: popover; its displayed totals
are +38.8 GB and +73.5 GB. Raw evidence is in the task's `r6-installed-real` folder, with `growth-budget.log`, `.err`, `.json`,
`growth.growth-paint` and `installed-proof.json`; the delivery screenshot is `evidence/what-grew-installed.png`.

## Size budget

The release exe is at most 800 KB (CUI's own hello app is about 250 KB). The build fails over it.

## Memory budget

Folder sizes keep an in-memory cache (`src/foldersize.c`, nothing is written to disk): at most 65,536 entries and 24 MB for
their path keys and records (an entry is about 80 bytes plus its path), about 1 MB for the hash table, and 8 walk buffers of
128 KB, one per worker. The oldest entries leave first, never one that is shown or being measured, so a shown folder may keep
the cache above its cap until it is left. Budget, Details view, 1280x800, all sizes in: working set at most 120 MB for a
small folder and at most 175 MB for E:\w (539,000 folders; the cache sits at its cap, the rest is the walk and the window).
Measured: 106 to 110 MB for E:\w\dio-file-manager, 164 MB for E:\w.

Time and CPU budgets, each a check that fails over it: entering E:\w, every child size is in within 30 s (9.4 s with 8 workers
on this 16-core machine, 40 s with 4; a walk is below-normal priority and costs about 55 CPU-seconds once); idle CPU below
0.1 % of one core when no measurement runs (0.0 %, also with a writer of 20 writes a second on the drive); the longest
message delay of the window below 50 ms.

## Window: the header is the title bar

- **Drag and resize.** Empty header space is the caption: drag moves the window, double click
  maximizes or restores, right click opens the system menu, Alt+Space too. Every header control
  (menu, back, forward, path bar or search field, search, view options, the job ring)
  is marked and never drags. The top 5 px and the corners resize; the other edges resize through
  Windows' own frame, which is only 8 px wide, drawn in the hairline colour (no Windows grey).
- **Narrow windows.** The window buttons never leave the window (`plan_header` in `src/ui_chrome.c`
  budgets the content header's width). The path bar takes the free width and shrinks first, down to 144 px,
  then search moves into the main menu (Search Current Folder). View options stay in the header (the grid and list choice
  is inside its menu, so nothing else leaves); Back and Forward never
  leave it in a wide window. Below 683 px the sidebar is a sheet, Back, Forward and view options sit in
  the bottom bar, and the main menu
  button sits in the content header, left of the window buttons. The menu scrolls when the window is
  too short for it. About 32 px of empty header stay for dragging while the path bar is above 144 px.
- **A long path never leaves the path bar.** The bar is given exactly the width `plan_header` budgets, in every header layout, so it never 
  runs under search, view options or the window buttons (GNOME Files and Explorer do the same). When the segments do not fit, the oldest ones 
  collapse first, from the left, into one "..." button right after the Home or drive icon; it opens a menu of the hidden folders, and each opens 
  that folder. The current folder is the last to shrink, and when its name alone is too long it is cut with an ellipsis at its end. 
  The typing field (Ctrl+L) has the same width.
- **Window buttons** sit at the right end of the content header, 12 px after the view-options
  button: minimize, maximize or restore, close. Each is a 24 px circle with a 16 px glyph, as in
  libadwaita. The circle is always there: the foreground colour at 10% at rest, 15% on hover, 20%
  pressed, in both themes. All three glyphs have the same stroke width (the diagonals of the close
  glyph are drawn a little thinner so it does not look heavier). The maximize button answers
  Windows' hit test (`HTMAXBUTTON`), so Windows 11's snap layouts open from it.
- **Inactive window.** The header icons, the glyphs and the circles dim; the content does not.
  The main menu icon is dimmed by a click-through veil because CUI gives that icon no colour option.
- **Maximized.** The client area is the monitor's work area; the frame Windows overhangs is cut off,
  so our header sits at the screen's top edge.
- **Border.** `DWMWA_BORDER_COLOR` is the hairline colour for the theme; the immersive dark mode
  flag follows the theme so the system menu matches.

## Icon

A folder tile in the accent colour, drawn by `design/icon/build_icon.py` from `design/icon/*.svg`
into `src/dio-file-manager.ico` (16, 20, 24, 32, 48, 64, 128 and 256 px). The small frames have a
1.5 px margin around the tile and a folder that fills 80% of its width so they stay readable.
The .ico is embedded through `src/dio-file-manager.rc`; `chrome_win.c` also sends it as the
window's big and small icon (again after a DPI change). It is a temporary icon until Omid supplies one.

