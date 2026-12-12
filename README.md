# Brisa Files (`explorer`)

Native dual-pane file explorer for BrisaOS, built with `libui.a` and static `musl-gcc`. It pairs a Windows 11-inspired Fluent look (Mica, Light/Dark/High Contrast) with a Total Commander-style keyboard workflow.

- **Binary:** `/bin/explorer`
- **App ID:** `org.brisa.explorer` (descriptor: [`share/apps/explorer.app`](share/apps/explorer.app))
- **Roadmap:** [`ROADMAP.md`](ROADMAP.md)

## Features

- **Dual pane by default** (`--single` for one pane, `Ctrl+Shift+D` to toggle, `Tab` to switch panes), with tabs (`Ctrl+T`, `Ctrl+W`, `Ctrl+Tab`), Back/Forward/Up, clickable breadcrumbs and an editable path bar (`Ctrl+L`).
- **Details and Icons views**, directory-first sorting by Name, Size, Type or Modified, and a hidden files toggle (`Ctrl+H`). Large folders are virtualized: only visible rows are painted.
- **Total Commander marking model:** the cursor and the marks are independent. `Insert` marks and advances, `Space` toggles, `Shift`+arrows mark a range, Numpad `+` / `-` / `*` mark all, unmark all or invert. Operations act on the marked items, or on the item under the cursor.
- **Non-blocking file operations:** copy, move (with cross-filesystem fallback), rename, new folder and delete run in cancellable batches with a progress dialog and real error reporting.
- **Search:** instant in-folder filter (`Ctrl+F`), recursive subtree search with `*` globs (`Alt+F7`), and quick search by typing a name prefix in a pane.
- **Trash:** XDG-style (`~/.local/share/Trash`, falling back to `/tmp/.brisa-trash`) with restore and empty.
- **Drives:** sidebar with Quick Access and removable drives under `/media`, capacity indicators and safe eject.
- **File associations:** opens files with the matching `/usr/share/apps/*.app` app.
- **Localization:** English and Spanish.
- **~0% idle CPU:** no polling timers; the view refreshes on navigation, `Ctrl+R`, finished operations or mount changes.

## Keyboard shortcuts

| Key | Action |
| :--- | :--- |
| `F3` | View: open the file with its app, or enter the folder |
| `F4` | Edit (`editor` app, else the default app) |
| `F5` / `F6` | Copy / Move to the other pane (asks for the target folder first) |
| `Shift+F6` | Rename |
| `F7` | New folder |
| `F8` / `Shift+F8` | Delete to Trash / Delete permanently |
| `Alt+F7` | Recursive search |
| `Ctrl+R` | Refresh |
| `Ctrl+Shift+D` | Toggle single / dual pane |
| `Tab` | Switch active pane |
| `Ctrl+U` | Swap panels |
| `Ctrl+Left` / `Ctrl+Right` | Show the folder under the cursor in the left / right panel |
| `Ctrl+PgUp` / `Backspace` | Go to the parent folder |
| `Ctrl+PgDn` / `Enter` | Enter the folder under the cursor |
| `Ctrl+\` | Go to `/` |
| `Alt+Left` / `Alt+Right` / `Alt+Up` | Back / Forward / Up |
| `Ctrl+T` / `Ctrl+W` / `Ctrl+Tab` | New tab / Close tab / Next tab |
| `Ctrl+L` | Edit the path |
| `Ctrl+F` | Filter the current folder |
| `Ctrl+H` | Show / hide hidden files |
| `Ctrl+A` | Select all |
| `Esc` | Clear quick search |
| `Alt+F4` | Exit |

The function keys are also shown as a clickable keycap bar above the status bar.

## Usage

```
explorer [options] [path]
```

| Option | Description |
| :--- | :--- |
| `path` | Folder to open (default: `$HOME`, else `/`) |
| `--single` / `--dual` | Start with one pane / two panes (default) |
| `--view details\|icons` | Initial view |
| `--theme light\|dark\|hc` | Theme (`hc` = High Contrast) |
| `--accent RRGGBB` | Accent color |
| `--lang en\|es` | Interface language |
| `--text-scale N` | Text scale factor |
| `--width N` / `--height N` | Initial window size |
| `--maximized` | Start maximized |
| `--no-anim` | Disable animations |
| `-v` | Verbose output |
| `-h`, `--help` | Show help |

## Build & test

Requires an already-built BrisaOS repository (`make` in `../../os`, or set `BRISA_OS_DIR=...`). Everything builds inside Linux (WSL/Ubuntu).

```bash
make check       # compile every source with -Werror
make             # build/explorer (static)
make unit-test   # host unit tests (tests/test_explorer.cpp)
make install DESTDIR=...   # installs /bin/explorer and the .app descriptor
```

From the BrisaOS repository:

```bash
make run-app APP=explorer ARGS="--theme dark"   # run on host Wayland (WSLg/Linux), no QEMU
bash scripts/test-explorer.sh                    # headless QEMU integration test
```

## Source layout

| File | Contents |
| :--- | :--- |
| `src/fs_model.*` | Directory listing, metadata, sorting |
| `src/trash.*` | XDG Trash: move, restore, empty |
| `src/drives.*` | Mount discovery, capacity, unmount |
| `src/assoc.*` | `.app` file associations and launching |
| `src/search.*` | Instant filter and recursive search |
| `src/file_ops.*` | Chunked copy / move / rename / delete queue |
| `src/nav_chrome.*` | Tab bar, navigation buttons, breadcrumbs, path bar |
| `src/sidebar.*` | Quick Access and Drives sidebar |
| `src/file_pane.*` | Details / Icons pane, cursor, marks, pane header and footer |
| `src/status_bar.*` | Status bar |
| `src/fkey_bar.*` | Function-key keycap bar |
| `src/main.cpp` | Window, options, key bindings, dialogs |
| `tests/test_explorer.cpp` | Host unit tests |
