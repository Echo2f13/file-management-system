# File System Directories and File Management

A desktop file manager for Windows, written in Python with a PySide6 (Qt) interface.
It works on the real files and folders on your computer. You can browse, create, open, edit, rename, copy, move, delete,
restore, search and analyse them. Every risky action can be undone.

![Main window](docs/screenshots/main-window.png)

---

## Features

| Area | What you can do |
|---|---|
| **Files** | Create a file, open and edit text files in the built-in editor, open any file in its Windows app, rename, copy, move, delete |
| **Folders** | Create folders and folders inside folders, rename, copy, move and delete whole folders |
| **Navigation** | Folder tree of all drives, Quick access (Home, Desktop, Documents, Downloads, drives, recent folders), Back / Forward / Up, type any path in the address bar |
| **Listing** | Name, size, type, date modified and date created for every item, sort by any column, folders kept on top, instant filter box |
| **Search** | Search a folder and all its sub-folders by name (contains / starts with / exact), extension, files or folders only, size range and date range |
| **Tree view** | The full folder tree with the size of every folder and its % of the parent, the 100 largest files, and space used per file type |
| **File size** | Size of any file, and the total size and file/folder count of any folder (Properties) |
| **Recycle Bin** | Deleted items go to the app's own Recycle Bin. Restore them to where they were, delete them permanently, or empty the bin |
| **Undo** | Ctrl+Z undoes the last create, rename, copy, move or delete. Up to 50 steps |
| **Safety** | Name checks (Windows' forbidden characters and reserved names), no overwriting (`report.txt` becomes `report (2).txt`), confirmation before deleting, read-only attribute, clear error messages |
| **Comfort** | Right-click menus, keyboard shortcuts (F1 lists them), auto-refresh when files change outside the app, long operations run in the background so the window never freezes, remembers window size and last folder |

| Search | Tree view |
|---|---|
| ![Search](docs/screenshots/search.png) | ![Tree view](docs/screenshots/tree-view.png) |
| **Recycle Bin** | **Properties** |
| ![Recycle Bin](docs/screenshots/recycle-bin.png) | ![Properties](docs/screenshots/properties.png) |

---

## Setup

### Requirements
- Windows 10 or 11
- Python **3.10 or newer** ([python.org/downloads](https://www.python.org/downloads/)). During installation, tick **"Add python.exe to PATH"**.

### Easy way (double-click)
1. Double-click **`setup.bat`**. It creates a private Python environment in `.venv` and installs PySide6. This needs internet and is only done once.
2. Double-click **`run.bat`** to start the app.

### Manual way (Command Prompt / PowerShell)
```bat
cd file-management-system
python -m venv .venv
.venv\Scripts\activate
pip install -r requirements.txt
python main.py
```

To open a specific folder straight away:
```bat
python main.py "D:\Projects"
```

### Run the tests
```bat
.venv\Scripts\activate
python -m pytest
```
30 automated tests cover the data structures, every file operation, undo, the Recycle Bin, search, and the main window.
The tests only use temporary folders and never touch your own files.

---

## How to use

| To... | Do this |
|---|---|
| Open a folder | Double-click it, or click it in the folder tree, or type its path in the address bar and press Enter |
| Go back / up | Back and Up buttons, Alt+Left, Backspace |
| Create a file or folder | **New File** / **New Folder** on the toolbar, or right-click an empty area |
| Edit a text file | Double-click a `.txt`, `.md`, `.csv`, `.py`... file, or right-click → **Edit as Text**. Save with Ctrl+S |
| Rename | Select, press **F2** |
| Copy / move | Select, **Ctrl+C** (copy) or **Ctrl+X** (cut), open the destination folder, **Ctrl+V** |
| Delete | Select, press **Delete**. Items go to the Recycle Bin. **Shift+Delete** deletes permanently |
| Undo | **Ctrl+Z** (the Undo button shows what will be undone) |
| Restore a deleted item | **Recycle Bin** → select → **Restore** |
| Search | **Search** (Ctrl+F), fill in any filters, press Enter. Double-click a result to jump to it |
| See what uses space | **Tree View** (Ctrl+T) on the current or selected folder |
| See size / dates / make read-only | Select, **Properties** (Alt+Enter) |
| Filter the current folder | Type in the "Filter this folder..." box (Ctrl+E) |

Press **F1** inside the app for the full list of keyboard shortcuts.

---

## Data structures used

| Data structure | Used for | Why |
|---|---|---|
| **Stack** (×2) | Back / Forward navigation | The folder you left last is the first one Back returns to. O(1) push/pop |
| **Bounded stack** (deque) | Undo history | The newest action is undone first. Memory is capped at 50 actions |
| **N-ary tree** (`DirNode`) | Tree view, folder sizes | A folder hierarchy is a tree. One post-order pass totals every folder's size in O(n) |
| **Trie** (prefix tree) | "Name starts with" / exact-name search | Walks only the letters typed, not every file name. O(P + k) |
| **Hash maps** (dict) | Extension → files, path → details, Recycle Bin entries, icon cache | O(1) lookups |
| **Heap** (`heapq`) | Largest files | Top 100 out of n files in O(n log k) without sorting everything |
| **LRU cache** | Recent folders in Quick access | Keeps the 10 most recent, drops the oldest automatically |
| **Iterative DFS** with an explicit stack | Scanning folders | Very deep folder trees cannot crash with a recursion error |

All of them are in [`filemanager/core/datastructures.py`](filemanager/core/datastructures.py) and
[`filemanager/core/index.py`](filemanager/core/index.py).

---

## Diagrams

Flowcharts and system analysis & design diagrams are in **[docs/DIAGRAMS.md](docs/DIAGRAMS.md)**:
system architecture, use case diagram, DFD level 0 and level 1, class diagram, three flowcharts (program flow, paste, search),
two sequence diagrams (delete + undo, search), a state diagram and a data structures map.

To see them as pictures, or export them as PDF, open **[docs/diagrams.html](docs/diagrams.html)** in Chrome or Edge.
It needs internet to draw the diagrams. Then press **Ctrl+P → Save as PDF**.
After editing `DIAGRAMS.md`, rebuild the page with `python docs/build_diagrams_html.py`.

---

## Project structure

```
file-management-system/
├── main.py                     entry point
├── setup.bat / run.bat         one-click setup and start
├── requirements.txt
├── filemanager/
│   ├── core/                   logic, no GUI code
│   │   ├── datastructures.py   Stack, BoundedStack, Trie, DirNode tree, LRUCache
│   │   ├── fs_ops.py           every file/folder operation + undo
│   │   ├── recycle_bin.py      delete / restore / purge / empty
│   │   ├── index.py            folder scan, search, sizes, largest files
│   │   ├── history.py          back / forward / recent folders
│   │   └── utils.py            name validation, size and date formatting
│   └── ui/                     PySide6 interface
│       ├── main_window.py      main window, toolbar, menus, file list
│       ├── dialogs.py          editor, properties, search, tree view, recycle bin
│       ├── file_model.py       table model, sorting, icon cache
│       ├── workers.py          background threads
│       └── style.py            look and feel
├── tests/                      pytest suite (core + GUI)
└── docs/                       diagrams, screenshots
```

## Notes

- The Recycle Bin is the app's own. It lives in `%LOCALAPPDATA%\FileManager\RecycleBin`, so items deleted here
  are restored from the app, not from the Windows Recycle Bin.
- Folders that Windows does not let your account read (some system folders) are skipped during search and tree view.
  The app tells you how many were skipped.
- Search and tree view stop after 500,000 items, so pointing them at a whole drive stays responsive.
  The app says when this happens.
