# File System Directories and File Management

A desktop file manager for Windows, written in **C** with a **GTK 4** interface.
It works on the real files and folders on your computer. You can browse, create, open, edit, rename, copy, move, delete,
restore, search and analyse them. Every risky action can be undone.

![Main window](docs/screenshots/main-window.png)

---

## Features

| Area | What you can do |
|---|---|
| **Files** | Create a file, open and edit text files in the built-in editor, open any file in its Windows app, rename, copy, move, delete |
| **Folders** | Create folders and folders inside folders, rename, copy, move and delete whole folders |
| **Navigation** | Folder tree of all drives, Quick access (Home, Desktop, Documents, Downloads, drives, recent folders), Back / Forward / Up, type any path in the path box |
| **Listing** | Name, size, type, date modified and date created for every item, sort by any column, folders kept on top, instant filter box |
| **Search** | Search a folder and all its sub-folders by name (contains / starts with / exact), extension, files or folders only, size range, date range, and **text inside the files** (shows the line it was found on) |
| **Compress / Extract** | Make any file smaller with Huffman coding (`report.txt` → `report.txt.huf`) and get the original back. Shows how much was saved and the code of every byte |
| **Compare** | Compare two text files side by side: removed lines in red, added lines in green, jump from change to change |
| **Tree view** | The full folder tree with the size of every folder and its % of the parent, the largest files, and space used per file type |
| **File size** | Size of any file, and the total size and file/folder count of any folder (Properties) |
| **Recycle Bin** | Deleted items go to the app's own Recycle Bin. Restore them to where they were, delete them permanently, or empty the bin |
| **Undo** | Ctrl+Z undoes the last create, rename, copy, move or delete. Up to 50 steps |
| **Safety** | Name checks (Windows' forbidden characters and reserved names), no overwriting (`report.txt` becomes `report (2).txt`), confirmation before deleting, read-only and hidden attributes, clear error messages |
| **Comfort** | Right-click menus, keyboard shortcuts (F1 lists them), auto-refresh when files change outside the app, long operations run in the background so the window never freezes, remembers window size and last folder |

| Search | Tree view |
|---|---|
| ![Search](docs/screenshots/search.png) | ![Tree view](docs/screenshots/tree-view.png) |
| **Recycle Bin** | **Properties** |
| ![Recycle Bin](docs/screenshots/recycle-bin.png) | ![Properties](docs/screenshots/properties.png) |
| **Compress** | **Compare two files** |
| ![Compress](docs/screenshots/compress.png) | ![Compare](docs/screenshots/compare.png) |
| **Search text inside files** | |
| ![Search text](docs/screenshots/search-text.png) | |

---

## Setup

The app needs the **GCC** C compiler and **GTK 4.20 or newer**. On Windows both come from **MSYS2**.

### Easy way (double-click)
1. Double-click **`setup.bat`**. It:
   - looks for MSYS2 in `C:\msys64`, and installs it with `winget` if it is not there,
   - checks that GCC, make, pkg-config and GTK 4.20+ are installed, and installs or updates anything missing or too old,
   - prints the GCC and GTK versions it found, then builds the app.

   It needs internet the first time and takes a few minutes. When everything is already installed it skips straight to building.
2. Double-click **`run.bat`** to start the app.

If `winget` is not available (older Windows 10), install MSYS2 by hand from **[msys2.org](https://www.msys2.org)**
to the default folder `C:\msys64`, then run `setup.bat` again.

### Manual way
Install MSYS2 from [msys2.org](https://www.msys2.org), open **"MSYS2 UCRT64"** from the Start menu and run:
```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk4 mingw-w64-ucrt-x86_64-pkgconf make
gcc --version; pkg-config --modversion gtk4   # GTK must be 4.20 or newer
cd /c/path/to/file-management-system
make            # builds build/filemanager.exe
make run        # starts it
```

To open a specific folder straight away:
```bash
./build/filemanager.exe "D:\Projects"
```

### Make a copy that runs on any Windows PC
```bash
make dist
```
This puts `filemanager.exe` together with every DLL, icon and font setting it needs in **`build\dist`** (about 60 MB).
Copy that folder to any Windows 10/11 PC and double-click `filemanager.exe`; MSYS2 is not needed there.

### Run the tests
```bash
make test       # 39 tests: data structures, file operations, undo, Recycle Bin, search,
                #   suffix array, Two-Way, Huffman and LCS (each checked against a simple version on random input)
make test-gui   # opens the real window and drives every button, dialog and shortcut
```
The tests only use temporary folders and never touch your own files.

---

## How to use

| To... | Do this |
|---|---|
| Open a folder | Double-click it, or click it in the folder tree, or type its path in the path box and press Enter |
| Go back / up | Back and Up buttons, Alt+Left, Backspace |
| Create a file or folder | **New File** (Ctrl+N) / **New Folder** (Ctrl+Shift+N), or right-click an empty area |
| Edit a text file | Double-click a `.txt`, `.md`, `.csv`, `.c`... file, or right-click → **Edit as Text**. Save with Ctrl+S |
| Rename | Select, press **F2** |
| Copy / move | Select, **Ctrl+C** (copy) or **Ctrl+X** (cut), open the destination folder, **Ctrl+V** |
| Delete | Select, press **Delete**. Items go to the Recycle Bin. **Shift+Delete** deletes permanently |
| Undo | **Ctrl+Z** or the **Undo** button |
| Restore a deleted item | **Recycle Bin** (Ctrl+B) → select → **Restore** |
| Search | **Search** (Ctrl+F), fill in any filters, press Enter. Double-click a result to jump to it |
| Find words inside files | **Search** → type them in **Containing** (upper/lower case does not matter) |
| Compress / extract | Select files → **Compress** (makes `name.huf`). Select a `.huf` file → **Extract** |
| Compare two text files | Select two files → **Compare** (Ctrl+D). With one file selected, it asks for the other |
| See what uses space | **Tree View** (Ctrl+T), or right-click a folder → **Tree View of This Folder** |
| See size / dates / make read-only | Select, **Properties** (Alt+Enter) |
| Show hidden files | **Hidden files** button or Ctrl+H |
| Filter the current folder | Type in the Filter box (Ctrl+E) |

Press **F1** inside the app for the full list of keyboard shortcuts.

---

## Data structures used

All of them are written by hand in [`src/ds.c`](src/ds.c); GLib is only used for plain arrays, queues and hash tables.

| Data structure | Used for | Why |
|---|---|---|
| **Stack** (`FmStack`, ×2) | Back / Forward navigation | The folder you left last is the first one Back returns to. O(1) push/pop |
| **Ring buffer** (`FmRing`) | Undo history | The newest action is undone first. Memory is capped at 50 actions; the oldest is dropped |
| **N-ary tree** (`FmDirNode`) | Tree view, folder sizes | A folder hierarchy is a tree. One bottom-up pass totals every folder's size in O(n) |
| **Trie** (`FmTrie`) | "Name starts with" search | Walks only the letters typed, not every file name. O(P + k) |
| **Hash tables** (`GHashTable`) | Exact-name search, Recycle Bin entries | O(1) lookups |
| **Min-heap** (`FmHeap`) | Largest files | Top k out of n files in O(n log k) without sorting everything |
| **LRU cache** (`FmLru`) | Recent folders in Quick access | Keeps the 10 most recent, drops the oldest automatically |
| **Iterative DFS** with an explicit stack | Scanning, copying and deleting folders | Very deep folder trees cannot overflow the call stack |

## Algorithms (design and analysis)

| Feature | Algorithm | Technique | Cost |
|---|---|---|---|
| **Name contains...** search | **Suffix array** built with **SA-IS** (Nong, Zhang & Chan 2009). All names are glued into one text; every name containing the word sits in one block of the sorted suffixes, found with two binary searches | Induced sorting, recursion on a half-size problem | build O(n), search O(m log n + k) |
| **Text inside files** | **Two-Way string matching** (Crochemore & Perrin 1991) with a **rare-byte skip** (the trick used by ripgrep and glibc): `memchr` jumps to the rarest letter of the word, Two-Way checks the spot | Critical factorization of the pattern | O(n + m) worst case, O(1) extra memory |
| **Compress / Extract** | **Huffman coding**: join the two rarest groups (taken from a min-heap) until one tree is left; common bytes get short codes | Greedy | O(n + k log k), k ≤ 256 |
| **Compare two files** | **Longest Common Subsequence** of the lines with **Hirschberg's algorithm**: the LCS table with only two rows, split in the middle and solved half by half | Dynamic programming + divide and conquer | O(n·m) time, O(n + m) memory |

Measured on a normal laptop:

| Test | Simple way | This app |
|---|---|---|
| Names containing "report" among 500,000 names | read every name: about 6 ms | suffix array finds the block in about 0.0002 ms (then time proportional to the matches) |
| A word in a 200 MB text file | simple loop: about 120 ms | about 20 ms (10 GB/s), as fast as the C library's tuned `strstr` |
| Worst case: "aaa...ab" in 20 MB of "a" | C library `strstr`: 2,174 ms | 1.4 ms |

The code is in [`src/strsearch.c`](src/strsearch.c), [`src/huffman.c`](src/huffman.c) and [`src/textdiff.c`](src/textdiff.c).

---

## Diagrams

Flowcharts and system analysis & design diagrams are in **[docs/DIAGRAMS.md](docs/DIAGRAMS.md)**:
system architecture, use case diagram, DFD level 0 and level 1, structure diagram, five flowcharts (program flow, paste, search,
Huffman compress/extract, Hirschberg compare), two sequence diagrams (delete + undo, search), a state diagram,
a data structures map and a picture of how the fast search works.

To see them as pictures, or export them as PDF, open **[docs/diagrams.html](docs/diagrams.html)** in Chrome or Edge.
It needs internet to draw the diagrams. Then press **Ctrl+P → Save as PDF**.

---

## Project structure

```
file-management-system/
├── Makefile                build, test, run, dist
├── setup.bat / run.bat     one-click setup and start
├── src/
│   ├── main.c              entry point, starts the GtkApplication
│   ├── ds.c / ds.h         stack, ring buffer, trie, folder tree, LRU cache, heap
│   ├── fsops.c / .h        every file/folder operation + undo
│   ├── recyclebin.c / .h   delete / restore / purge / empty
│   ├── scan.c / .h         folder scan, search, sizes, largest files
│   ├── history.c / .h      back / forward / recent folders
│   ├── strsearch.c / .h    suffix array (SA-IS) and Two-Way text search
│   ├── huffman.c / .h      compress / extract (.huf)
│   ├── textdiff.c / .h     compare two text files (Hirschberg LCS)
│   ├── util.c / .h         name checks, size and date formatting
│   ├── window.c / .h       main window, toolbar, menus, file list, folder tree
│   ├── dialogs.c / .h      editor, properties, search, tree view, recycle bin, help
│   ├── item.c / .h         list rows and their emoji icons
│   └── theme.c / .h        colours and fonts (CSS)
├── tests/
│   ├── test_core.c         logic tests (no window)
│   └── test_gui.c          drives the real window
└── docs/                   diagrams, screenshots
```

`ds`, `fsops`, `recyclebin`, `scan`, `history`, `util`, `strsearch`, `huffman` and `textdiff` use only C and GLib (no GTK), so the logic is tested without opening a window.

## Notes

- The Recycle Bin is the app's own. It lives in `%LOCALAPPDATA%\FileManagerC\RecycleBin`, so items deleted here
  are restored from the app, not from the Windows Recycle Bin.
- Settings (window size, last folder, hidden files on/off) are saved in `%LOCALAPPDATA%\FileManagerC\settings.ini`.
- Folders that Windows does not let your account read (some system folders) are skipped during search and tree view.
- Search and tree view stop after 1,000,000 items, so pointing them at a whole drive stays responsive.
  The app says when this happens.
