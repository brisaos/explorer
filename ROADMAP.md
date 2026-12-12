# Brisa Files (`explorer`) — Roadmap

Native dual-pane file explorer for **BrisaOS** (Roadmap task **11.2**), built with `libui.a` and static `musl-gcc`.

- **Display name:** `Brisa Files`
- **Binary / App ID:** `/bin/explorer` (`org.brisa.explorer`)
- **Design goals:** Fast directory navigation, dual-pane workflow, instant + recursive search, Fluent Windows 11-inspired UI (Mica, Light/Dark/High Contrast), and minimal RAM / ~0% idle CPU.

---

## Architecture & Performance Principles

1. **Virtualized viewport rendering:** Directories with thousands of entries hold only a compact `Vec<DirEntry>` and paint/hit-test only the visible rows or grid tiles in the viewport (no `ui::Widget` allocation per file).
2. **Non-blocking incremental search & file operations:** Recursive search and chunked copy/move/delete execute via `ui::EventLoop::post_idle` batches so the UI remains responsive and operations can be cancelled immediately.
3. **~0% idle CPU:** No background polling timers when idle; refreshes happen on navigation, explicit refresh (`F5`), completed file operations, or `/media` mount changes.

---

## Milestones

### Stage 1 — Filesystem Model, Trash, Associations & Drives
- [x] **1.1** Directory listing (`opendir`/`readdir` + `lstat`), metadata formatting, directory-first sorting (Name, Size, Type, Modified; ascending/descending), and hidden files toggle (`Ctrl+H`).
- [x] **1.2** XDG-style Trash (`$HOME/.local/share/Trash/{files,info}` with `/tmp/.brisa-trash` fallback): `.trashinfo` metadata (original path + deletion date), move to trash, restore, and empty trash.
- [x] **1.3** Removable drives & mount discovery (`/proc/mounts` + `/media/*` from `devd`), `statvfs` free/used capacity reporting, and safe unmount (`umount2`).
- [x] **1.4** `.app` file associations (`/usr/share/apps/*.app`): launch matching apps (`bterm`, editor, image viewer, etc.) via `fork` + `exec` with `%f` expansion and fallback by extension.

### Stage 2 — Fast Search & Progress-Tracked File Operations
- [x] **2.1** Instant in-folder filter (`Ctrl+F`) as you type with zero extra disk I/O.
- [x] **2.2** Non-blocking recursive subtree search (case-insensitive substring / `*` glob) running in cancellable `EventLoop` batches, displaying relative paths and opening results in place.
- [x] **2.3** Chunked non-blocking copy, move (including cross-filesystem `EXDEV` fallback), rename (`F2`), new folder (`Ctrl+Shift+N`), and delete queue with a Fluent modal progress dialog (`ui::ProgressBar`, active file, item/byte counts, Cancel button) and real error reporting.

### Stage 3 — Fluent UI: Dual Pane, Tabs, Breadcrumbs & Views
- [x] **3.1** Mica window backdrop, top tab bar (`Ctrl+T`, `Ctrl+W`, `Ctrl+Tab`), Back / Forward / Up (`Alt+Left/Right/Up`), Refresh (`Ctrl+R`), clickable Breadcrumbs + editable path bar (`Ctrl+L`), and integrated search box.
- [x] **3.2** Navigation sidebar: Quick Access (*Home*, *Root*, *Tmp*, *Trash*) + *Drives* section with capacity indicator and eject button for removable media.
- [x] **3.3** Single and Dual-Pane split view (`Ctrl+Shift+D`, `Tab` to switch active pane), toolbar + pane-to-pane Copy (`F5`) and Move (`F6`) actions, Details list view (sortable column headers) and Icons grid view, multi-selection (`Ctrl+Click`, `Shift+Click`, `Ctrl+A`), and right-click context menu.
- [x] **3.4** Status bar (item count, selection count/size, free disk space), Light / Dark / High Contrast themes, keyboard accessibility, and English/Spanish (`en`/`es`) localization.

### Stage 4 — Verification & OS Integration
- [x] **4.1** Host unit tests (`tests/test_explorer.cpp`): listing/sorting, breadcrumbs, instant & recursive search, copy/move/rename/cross-fs operations, Trash + restore, `.app` associations, and Light/Dark single & dual-pane canvas rendering.
- [x] **4.2** BrisaOS integration (`share/apps/explorer.app`, `Makefile` with `install`/`unit-test`/`check`) and headless QEMU test (`scripts/test-explorer.sh`) verifying Light/Dark screenshots, dual-pane toggle (`Ctrl+Shift+D`), folder creation + search, and `Alt+F4` clean exit.

### Stage 5 — Total Commander Workflow, Modern Look
- [x] **5.1** Cursor and marks are independent (Total Commander model): arrows move the cursor without marking, `Insert` marks and advances, `Space` toggles, `Shift`+arrows mark the passed range, Numpad `+` / `-` / `*` mark all / unmark all / invert. Operations act on the marked items, or on the item under the cursor when nothing is marked. Marked names are drawn in the accent color; the cursor is an accent outline (dimmed in the inactive pane).
- [x] **5.2** `..` parent row pinned at the top of every folder except `/` (never marked or used as an operation target). `Enter` on it, `Backspace` and *Up* go to the parent folder and put the cursor back on the folder you came from. Status bar counts exclude the `..` row.
- [x] **5.3** Total Commander function keys and a clickable keycap bar above the status bar: `F3` View (opens the file with its app, enters folders), `F4` Edit (the `editor` app, else the default app), `F5` Copy / `F6` Move to the other pane, `Shift+F6` Rename, `F7` New Folder, `F8` Delete (`Shift+F8` permanently), `Alt+F4` Exit. Refresh is `Ctrl+R` only; the split toggle moves from `F3` to `Ctrl+Shift+D`.
- [x] **5.4** `F5` / `F6` ask for the target folder first (Total Commander style): the dialog names the items and is prefilled with the other pane's folder (the current one in single-pane mode). The path can be edited; relative paths resolve against the source folder and a missing target folder is reported instead of copying.
- [x] **5.5** Per-pane chrome: the dual-pane header shows a location icon, the path and a free-space pill; every pane has a footer with a Total Commander-style summary (`3 folders · 6 files · 52.5 KiB`, or `2 of 9 marked · 20.0 KiB of 52.5 KiB` in the accent color). The Details view keeps the *Modified* column at dual-pane widths.
- [x] **5.6** Total Commander panel commands: `Ctrl+U` swaps the panels, `Ctrl+Left` / `Ctrl+Right` show the folder under the cursor (or the current one) in the left / right panel, `Ctrl+\` goes to `/`, `Ctrl+PgUp` / `Ctrl+PgDn` go up / enter the folder under the cursor, `Alt+F7` starts a recursive search. Quick search: typing letters in a pane jumps to the first name with that prefix (reset after 1 s; shown as a pill in the footer; `Esc` clears it).
