# System Analysis and Design Diagrams

Diagrams for **File System Directories and File Management**. They are written in Mermaid, so they
render on GitHub and in VS Code (with the *Markdown Preview Mermaid Support* extension).
To view all of them as pictures, or save them as PDF, open [`diagrams.html`](diagrams.html) in a browser
and press **Ctrl+P → Save as PDF**.

1. [System architecture](#1-system-architecture)
2. [Use case diagram](#2-use-case-diagram)
3. [Data flow diagram, level 0 (context)](#3-data-flow-diagram-level-0-context)
4. [Data flow diagram, level 1](#4-data-flow-diagram-level-1)
5. [Class diagram](#5-class-diagram)
6. [Flowchart: overall program flow](#6-flowchart-overall-program-flow)
7. [Flowchart: paste (copy / move)](#7-flowchart-paste-copy--move)
8. [Flowchart: search](#8-flowchart-search)
9. [Sequence diagram: delete and undo](#9-sequence-diagram-delete-and-undo)
10. [Sequence diagram: search](#10-sequence-diagram-search)
11. [State diagram: life of a file](#11-state-diagram-life-of-a-file)
12. [Data structures map](#12-data-structures-map)

---

## 1. System architecture

Three layers. The GUI never touches the disk directly; every change goes through `FileOperations`.

```mermaid
flowchart TB
    User([User])
    subgraph UI["Presentation layer (PySide6)"]
        MW[MainWindow<br/>toolbar, menus, folder tree, file list]
        DLG[Dialogs<br/>Editor, Properties, Search,<br/>Tree View, Recycle Bin]
        TASK[Task<br/>background thread]
    end
    subgraph CORE["Logic layer (pure Python)"]
        OPS[FileOperations<br/>create, rename, copy, move,<br/>delete, edit, undo]
        NAV[NavigationHistory<br/>back / forward / recent]
        IDX[FileIndex<br/>scan, search, sizes]
        BIN[RecycleBin<br/>delete, restore, purge]
        DS[Data structures<br/>Stack, BoundedStack, Trie,<br/>DirNode tree, LRUCache, heap, dict]
    end
    subgraph STORE["Storage layer"]
        FS[(Windows file system<br/>real files and folders)]
        BINDIR[(Bin folder + index.json<br/>%LOCALAPPDATA%\FileManager)]
        SET[(QSettings<br/>window size, last folder)]
    end

    User --> MW
    MW --> DLG
    MW --> TASK
    DLG --> TASK
    MW --> OPS
    MW --> NAV
    DLG --> IDX
    DLG --> OPS
    TASK --> OPS
    TASK --> IDX
    OPS --> BIN
    OPS --> DS
    NAV --> DS
    IDX --> DS
    OPS --> FS
    IDX --> FS
    BIN --> BINDIR
    MW --> SET
```

## 2. Use case diagram

```mermaid
flowchart LR
    User(["👤 User"])

    subgraph System["File Manager"]
        direction TB
        UC1([Browse folders])
        UC2([Navigate: back / forward / up / address bar])
        UC3([Create file])
        UC4([Create folder])
        UC5([Open / edit text file])
        UC6([Rename item])
        UC7([Copy items])
        UC8([Move items])
        UC9([Delete to Recycle Bin])
        UC10([Delete permanently])
        UC11([Undo last action])
        UC12([Search by name, type, size, date])
        UC13([View folder tree and sizes])
        UC14([View properties / set read-only])
        UC15([Restore from Recycle Bin])
        UC16([Empty Recycle Bin])
        UC17([Filter current folder])
        UCV([Validate name])
        UCC([Confirm action])
    end

    User --- UC1 & UC2 & UC3 & UC4 & UC5 & UC6 & UC7 & UC8 & UC9
    User --- UC10 & UC11 & UC12 & UC13 & UC14 & UC15 & UC16 & UC17

    UC3 -. include .-> UCV
    UC4 -. include .-> UCV
    UC6 -. include .-> UCV
    UC9 -. include .-> UCC
    UC10 -. include .-> UCC
    UC16 -. include .-> UCC
```

## 3. Data flow diagram, level 0 (context)

```mermaid
flowchart LR
    U[/User/]
    P0((0<br/>File Manager<br/>System))
    D1[(D1 File system)]
    D2[(D2 Recycle Bin store)]
    D3[(D3 App settings)]

    U -- "commands, names, search filters, text edits" --> P0
    P0 -- "folder listings, search results, sizes, messages" --> U
    P0 -- "create / rename / copy / move / write" --> D1
    D1 -- "files, folders, sizes, dates" --> P0
    P0 -- "deleted items + metadata" --> D2
    D2 -- "restored items, bin listing" --> P0
    P0 -- "window size, last folder" --> D3
    D3 -- "saved preferences" --> P0
```

## 4. Data flow diagram, level 1

```mermaid
flowchart LR
    U[/User/]
    D1[(D1 File system)]
    D2[(D2 Recycle Bin store)]
    D4[(D4 Undo stack)]
    D5[(D5 Navigation history)]
    D6[(D6 File index:<br/>tree, trie, ext map)]

    P1((1.0<br/>Navigate &<br/>list folder))
    P2((2.0<br/>Create /<br/>rename / edit))
    P3((3.0<br/>Copy /<br/>move))
    P4((4.0<br/>Delete &<br/>restore))
    P5((5.0<br/>Undo))
    P6((6.0<br/>Search &<br/>analyse))

    U -- path / click --> P1
    P1 -- listing --> U
    P1 <--> D5
    D1 -- entries --> P1

    U -- name, text --> P2
    P2 -- write --> D1
    P2 -- action --> D4

    U -- selection, destination --> P3
    P3 -- copy / move --> D1
    P3 -- action --> D4

    U -- selection --> P4
    P4 -- move item + metadata --> D2
    D2 -- restored item --> P4
    P4 -- put back --> D1
    P4 -- action --> D4

    U -- Ctrl+Z --> P5
    D4 -- last action --> P5
    P5 -- reverse change --> D1
    P5 -- restore --> D2

    U -- filters --> P6
    D1 -- scan --> P6
    P6 <--> D6
    P6 -- results, sizes, largest files --> U
```

## 5. Class diagram

```mermaid
classDiagram
    direction LR

    class FileOperations {
        -bin: RecycleBin
        -_undo: BoundedStack
        +list_dir(folder, show_hidden) list~FileInfo~
        +get_info(path) FileInfo
        +read_text(path) str
        +write_text(path, text)
        +create_file(folder, name, content) str
        +create_folder(folder, name) str
        +rename(path, new_name) str
        +copy(paths, dest) tuple
        +move(paths, dest) tuple
        +delete(paths) tuple
        +delete_permanently(paths) list
        +set_readonly(path, readonly)
        +undo() str
        +can_undo() bool
    }
    class FileInfo {
        +name: str
        +path: str
        +is_dir: bool
        +size: int
        +modified: float
        +created: float
        +readonly: bool
        +hidden: bool
    }
    class Action {
        +description: str
        +undo: callable
    }
    class RecycleBin {
        +location: str
        -_entries: dict
        +delete(path) BinEntry
        +restore(entry_id) str
        +purge(entry_id)
        +empty()
        +entries() list~BinEntry~
    }
    class BinEntry {
        +id: str
        +name: str
        +original_path: str
        +deleted_at: float
        +size: int
        +is_dir: bool
    }
    class FileIndex {
        +root_path: str
        +tree: DirNode
        +trie: Trie
        +by_ext: dict
        +records: dict
        +build(max_entries, is_cancelled, progress)
        +search(criteria) list~FileRecord~
        +largest(k) list~FileRecord~
        +extension_summary() list
    }
    class SearchCriteria {
        +text: str
        +mode: str
        +extensions: tuple
        +min_size: int
        +max_size: int
        +modified_after: float
        +modified_before: float
    }
    class FileRecord {
        +name: str
        +path: str
        +is_dir: bool
        +size: int
        +modified: float
    }
    class NavigationHistory {
        +current: str
        -_back: Stack
        -_forward: Stack
        +recent: LRUCache
        +visit(path)
        +back() str
        +forward() str
    }
    class Stack {
        +push(item)
        +pop()
        +peek()
    }
    class BoundedStack {
        +push(item)
        +pop()
        +peek()
    }
    class Trie {
        +insert(name, path)
        +starts_with(prefix) list
    }
    class DirNode {
        +name: str
        +size: int
        +children: list
        +compute_sizes() int
        +count() tuple
    }
    class LRUCache {
        +put(key)
        +get(key)
        +keys_recent_first() list
    }
    class MainWindow {
        +navigate(path)
        +refresh()
        +new_file()
        +rename()
        +copy()
        +cut()
        +paste()
        +delete()
        +undo()
    }
    class SearchDialog
    class TreeViewDialog
    class RecycleBinDialog
    class PropertiesDialog
    class EditorDialog
    class Task {
        +start()
        +cancel()
        +report(count, text)
    }

    FileOperations o-- RecycleBin
    FileOperations *-- BoundedStack
    BoundedStack o-- Action
    FileOperations ..> FileInfo : creates
    RecycleBin *-- BinEntry
    FileIndex *-- DirNode
    FileIndex *-- Trie
    FileIndex *-- FileRecord
    FileIndex ..> SearchCriteria : uses
    DirNode o-- DirNode : children
    NavigationHistory *-- Stack
    NavigationHistory *-- LRUCache
    MainWindow --> FileOperations
    MainWindow --> NavigationHistory
    MainWindow ..> SearchDialog
    MainWindow ..> TreeViewDialog
    MainWindow ..> RecycleBinDialog
    MainWindow ..> PropertiesDialog
    MainWindow ..> EditorDialog
    MainWindow ..> Task
    SearchDialog --> FileIndex
    TreeViewDialog --> FileIndex
```

## 6. Flowchart: overall program flow

```mermaid
flowchart TD
    A([Start: run.bat / python main.py]) --> B[Create QApplication, apply light theme]
    B --> C[Open Recycle Bin store<br/>load index.json]
    C --> D{Folder given on<br/>command line?}
    D -- Yes --> E[Start folder = that folder]
    D -- No --> F{Last folder saved<br/>and still exists?}
    F -- Yes --> G[Start folder = last folder]
    F -- No --> H[Start folder = Home]
    E & G & H --> I[Show main window, list start folder]
    I --> J[/Wait for user action/]
    J --> K{Action}
    K -- Navigate --> L[Push current folder on Back stack<br/>list new folder]
    K -- New / Rename --> M{Name valid and<br/>not taken?}
    M -- No --> M1[Show error] --> J
    M -- Yes --> M2[Change disk, push Action on undo stack]
    K -- Copy / Cut --> N[Remember selected paths]
    K -- Paste --> O[Copy or move in background thread]
    K -- Delete --> P{User confirms?}
    P -- No --> J
    P -- Yes --> P1[Move items into Recycle Bin<br/>push Action on undo stack]
    K -- Undo --> Q[Pop last Action, run its undo]
    K -- Search / Tree View --> R[Scan folder in background,<br/>build index, show results]
    K -- Exit --> S[Save window size and last folder]
    L & M2 & N & O & P1 & Q & R --> T[Refresh list and status bar]
    T --> J
    S --> Z([End])
```

## 7. Flowchart: paste (copy / move)

```mermaid
flowchart TD
    A([Paste pressed]) --> B{Clipboard has<br/>existing paths?}
    B -- No --> B1[Clear clipboard] --> Z([Done])
    B -- Yes --> C{Cut or Copy?}
    C -- Cut --> D[Clear clipboard]
    D --> E[Next source]
    C -- Copy --> E
    E --> F{Folder pasted<br/>into itself?}
    F -- Yes --> F1[Add error message] --> K
    F -- No --> G{Same folder and Cut?}
    G -- Yes --> K
    G -- No --> H["Pick a free target name<br/>(report.txt → report (2).txt if taken)"]
    H --> I{Copy or Move}
    I -- Copy --> I1[copy file / copytree]
    I -- Move --> I2[shutil.move]
    I1 & I2 --> J{Succeeded?}
    J -- No --> F1
    J -- Yes --> J1[Remember new path]
    J1 --> K{More sources?}
    K -- Yes --> E
    K -- No --> L{Anything changed?}
    L -- Yes --> L1[Push one Action on undo stack]
    L -- No --> M
    L1 --> M[Refresh list, select new items]
    M --> N{Errors?}
    N -- Yes --> N1[Show error list]
    N -- No --> Z
    N1 --> Z
```

## 8. Flowchart: search

```mermaid
flowchart TD
    A([Search pressed]) --> B{Look-in folder exists?}
    B -- No --> B1[Show warning] --> Z([Done])
    B -- Yes --> C[Read filters into SearchCriteria]
    C --> D{Index for this folder<br/>already built and fresh?}
    D -- Yes --> H
    D -- No --> E[Background thread: iterative DFS with a stack]
    E --> F[For each entry: add DirNode to tree,<br/>name to Trie, file to extension map]
    F --> G{Stopped or<br/>500,000 items?}
    G -- No --> E
    G -- Yes --> G1[Post-order pass: folder sizes]
    G1 --> H{Choose candidate set}
    H -- "Starts with / exact name" --> H1[Trie prefix lookup]
    H -- Extensions given --> H2[Extension hash map lookup]
    H -- Otherwise --> H3[All records]
    H1 & H2 & H3 --> I[Filter by name, type, size, date]
    I --> J[Sort by name, show in table with count and time]
    J --> Z
```

## 9. Sequence diagram: delete and undo

```mermaid
sequenceDiagram
    actor User
    participant MW as MainWindow
    participant T as Task (thread)
    participant OPS as FileOperations
    participant BIN as RecycleBin
    participant FS as File system

    User->>MW: Select items, press Delete
    MW->>User: "Move to the Recycle Bin?"
    User->>MW: Yes
    MW->>T: start(ops.delete(paths))
    T->>OPS: delete(paths)
    loop each path
        OPS->>BIN: delete(path)
        BIN->>FS: move item into bin/<id>/
        BIN->>BIN: add BinEntry, save index.json
        BIN-->>OPS: BinEntry
    end
    OPS->>OPS: push Action("Delete n items") on undo stack
    OPS-->>T: (entries, errors)
    T-->>MW: finished
    MW->>MW: refresh list, update status bar

    User->>MW: Ctrl+Z
    MW->>T: start(ops.undo())
    T->>OPS: undo()
    OPS->>OPS: pop Action
    OPS->>BIN: restore(id) for each entry
    BIN->>FS: move item back to original folder
    BIN-->>OPS: restored path
    OPS-->>T: "Delete n items"
    T-->>MW: finished
    MW->>User: list refreshed, "Undone: Delete n items"
```

## 10. Sequence diagram: search

```mermaid
sequenceDiagram
    actor User
    participant SD as SearchDialog
    participant T as Task (thread)
    participant IDX as FileIndex
    participant FS as File system
    participant MW as MainWindow

    User->>SD: Enter filters, press Search
    alt index missing or folder changed
        SD->>T: start(FileIndex(root).build())
        loop iterative DFS
            T->>FS: scandir(folder)
            FS-->>T: entries
            T->>IDX: add to tree, trie, extension map
            T-->>SD: progress(count)
        end
        IDX->>IDX: compute_sizes() (post-order)
        T-->>SD: finished(index)
    end
    SD->>IDX: search(criteria)
    IDX-->>SD: matching records
    SD->>User: results table, count, time taken
    User->>SD: double-click a result
    SD->>MW: open_location(path)
    MW->>MW: navigate to parent folder, select item
```

## 11. State diagram: life of a file

```mermaid
stateDiagram-v2
    [*] --> Exists : create / copy / restore
    Exists --> Exists : rename / move / edit
    Exists --> ReadOnly : set read-only
    ReadOnly --> Exists : clear read-only
    Exists --> InRecycleBin : delete
    ReadOnly --> InRecycleBin : delete
    InRecycleBin --> Exists : restore / undo
    InRecycleBin --> [*] : delete permanently / empty bin
    Exists --> [*] : Shift+Delete (permanent)
    ReadOnly --> [*] : Shift+Delete (permanent)
```

## 12. Data structures map

```mermaid
flowchart LR
    subgraph Navigation
        S1[Stack: Back] --- S2[Stack: Forward]
        L1[LRUCache: recent folders]
    end
    subgraph Undo
        B1[BoundedStack of Actions<br/>max 50, oldest dropped]
    end
    subgraph Index["FileIndex (search & tree view)"]
        T1[DirNode n-ary tree<br/>post-order sizes]
        T2[Trie of names<br/>prefix search]
        H1[dict: extension → files]
        H2[dict: path → record]
        HP[heap: top-k largest files]
    end
    subgraph Bin["Recycle Bin"]
        H3[dict: id → BinEntry]
    end
    subgraph GUI
        H4[dict: extension → icon cache]
    end
```

| Data structure | Where | Why it fits | Cost |
|---|---|---|---|
| Stack (two of them) | `NavigationHistory` back / forward | Last folder visited is the first one you go back to | push/pop O(1) |
| Bounded stack (deque with max length) | Undo history in `FileOperations` | Undo reverses the latest action first; memory stays capped at 50 actions | push/pop O(1), oldest dropped O(1) |
| N-ary tree (`DirNode`) | `FileIndex.tree`, Tree View | A folder hierarchy *is* a tree; folder sizes come from one post-order pass | build O(n), sizes O(n) |
| Trie | `FileIndex.trie` | "Name starts with" search walks only the prefix, not every file | insert O(L), lookup O(P + k) |
| Hash map (dict) | extension → files, path → record, bin id → entry, icon cache | Constant-time lookups by key | O(1) average |
| Heap (`heapq.nlargest`) | Largest files report | Top-k without sorting everything | O(n log k) |
| LRU cache (OrderedDict) | Recent folders in Quick access | Keeps the 10 most recent, evicts the oldest automatically | O(1) |
| Iterative DFS with an explicit stack | Folder scanning | Very deep folders cannot overflow Python's recursion limit | O(n) |
