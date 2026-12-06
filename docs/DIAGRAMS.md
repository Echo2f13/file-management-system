# System Analysis and Design Diagrams

Diagrams for **File System Directories and File Management** (C / GTK 4 version). They are written in Mermaid, so they
render on GitHub and in VS Code (with the *Markdown Preview Mermaid Support* extension).
To view all of them as pictures, or save them as PDF, open [`diagrams.html`](diagrams.html) in a browser
and press **Ctrl+P → Save as PDF**.

1. [System architecture](#1-system-architecture)
2. [Use case diagram](#2-use-case-diagram)
3. [Data flow diagram, level 0 (context)](#3-data-flow-diagram-level-0-context)
4. [Data flow diagram, level 1](#4-data-flow-diagram-level-1)
5. [Structure (class) diagram](#5-structure-class-diagram)
6. [Flowchart: overall program flow](#6-flowchart-overall-program-flow)
7. [Flowchart: paste (copy / move)](#7-flowchart-paste-copy--move)
8. [Flowchart: search](#8-flowchart-search)
9. [Sequence diagram: delete and undo](#9-sequence-diagram-delete-and-undo)
10. [Sequence diagram: search](#10-sequence-diagram-search)
11. [State diagram: life of a file](#11-state-diagram-life-of-a-file)
12. [Data structures map](#12-data-structures-map)
13. [Flowchart: compress and extract (Huffman coding)](#13-flowchart-compress-and-extract-huffman-coding)
14. [Flowchart: compare two text files (Hirschberg LCS)](#14-flowchart-compare-two-text-files-hirschberg-lcs)
15. [How the fast search works (suffix array + Two-Way)](#15-how-the-fast-search-works-suffix-array--two-way)

---

## 1. System architecture

Three layers. The GUI files (`window.c`, `dialogs.c`) never touch the disk directly; every change goes through `fsops.c`.

```mermaid
flowchart TB
    User([User])
    subgraph UI["Presentation layer (GTK 4)"]
        MW[window.c<br/>main window, toolbar, menus,<br/>folder tree, file list]
        DLG[dialogs.c<br/>Editor, Properties, Search,<br/>Tree View, Recycle Bin]
        TASK[GTask<br/>background thread]
        LOOK[item.c / theme.c<br/>list cells, emoji icons, CSS]
    end
    subgraph CORE["Logic layer (plain C + GLib, no GTK)"]
        OPS[fsops.c<br/>create, rename, copy, move,<br/>delete, edit, undo]
        NAV[history.c<br/>back / forward / recent]
        IDX[scan.c<br/>scan, search, sizes]
        BIN[recyclebin.c<br/>delete, restore, purge]
        DS[ds.c<br/>FmStack, FmRing, FmTrie,<br/>FmDirNode, FmLru, FmHeap]
        UT[util.c<br/>name checks, formatting]
        STR[strsearch.c<br/>suffix array SA-IS,<br/>Two-Way matching]
        HUF[huffman.c<br/>compress / extract]
        DIF[textdiff.c<br/>LCS compare]
    end
    subgraph STORE["Storage layer"]
        FS[(Windows file system<br/>real files and folders)]
        BINDIR[(Bin folder + index.ini<br/>%LOCALAPPDATA%\FileManagerC)]
        SET[(settings.ini<br/>window size, last folder)]
    end

    User --> MW
    MW --> DLG
    MW --> TASK
    DLG --> TASK
    MW --> LOOK
    MW --> OPS
    MW --> NAV
    DLG --> IDX
    DLG --> OPS
    TASK --> OPS
    TASK --> IDX
    OPS --> BIN
    OPS --> DS
    OPS --> UT
    IDX --> STR
    DLG --> STR
    DLG --> DIF
    TASK --> HUF
    HUF --> FS
    DIF --> FS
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

    subgraph System["File Manager Pro"]
        direction TB
        UC1([Browse folders])
        UC2([Navigate: back / forward / up / path box])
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
        UC14([View properties / set read-only, hidden])
        UC15([Restore from Recycle Bin])
        UC16([Empty Recycle Bin])
        UC17([Filter current folder])
        UC18([Compress file])
        UC19([Extract .huf file])
        UC20([Compare two text files])
        UC21([Search text inside files])
        UCV([Check name])
        UCC([Confirm action])
    end

    User --- UC1 & UC2 & UC3 & UC4 & UC5 & UC6 & UC7 & UC8 & UC9
    User --- UC10 & UC11 & UC12 & UC13 & UC14 & UC15 & UC16 & UC17
    User --- UC18 & UC19 & UC20 & UC21
    UC21 -. extends .-> UC12
    UC18 -. include .-> UC11
    UC19 -. include .-> UC11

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
    D3[(D3 settings.ini)]

    U -- "commands, names, search filters, text edits" --> P0
    P0 -- "folder listings, search results, sizes, messages" --> U
    P0 -- "create / rename / copy / move / write" --> D1
    D1 -- "files, folders, sizes, dates" --> P0
    P0 -- "deleted items + details" --> D2
    D2 -- "restored items, bin listing" --> P0
    P0 -- "window size, last folder, hidden files on/off" --> D3
    D3 -- "saved preferences" --> P0
```

## 4. Data flow diagram, level 1

```mermaid
flowchart LR
    U[/User/]
    D1[(D1 File system)]
    D2[(D2 Recycle Bin store)]
    D4[(D4 Undo ring buffer)]
    D5[(D5 Navigation history)]
    D6[(D6 Scan:<br/>tree, trie, name table)]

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
    P4 -- move item + details --> D2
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

## 5. Structure (class) diagram

C has no classes, so each box is a `struct` and the functions that work on it (the module's "methods").

```mermaid
classDiagram
    direction LR

    class FmOps {
        +FmRecycleBin* bin
        +FmRing* undo
        +fm_create_file(folder, name, content) char*
        +fm_create_folder(folder, name) char*
        +fm_rename(path, new_name) char*
        +fm_copy(sources, dest, errors) GPtrArray*
        +fm_move(sources, dest, errors) GPtrArray*
        +fm_delete(paths, errors) int
        +fm_delete_permanently(paths, errors)
        +fm_read_text(path) char*
        +fm_write_text(path, text) gboolean
        +fm_set_attributes(path, readonly, hidden)
        +fm_undo() char*
        +fm_can_undo() gboolean
    }
    class FmFileInfo {
        +char* name
        +char* path
        +char* type_name
        +gboolean is_dir
        +gboolean hidden
        +gboolean readonly
        +gint64 size
        +gint64 modified
        +gint64 created
    }
    class FmAction {
        +UndoKind kind
        +char* description
        +GPtrArray* a
        +GPtrArray* b
    }
    class FmRecycleBin {
        +char* location
        +GHashTable* entries
        +GMutex lock
        +fm_bin_delete(path) char*
        +fm_bin_restore(id) char*
        +fm_bin_purge(id)
        +fm_bin_empty()
        +fm_bin_list() GPtrArray*
    }
    class FmBinEntry {
        +char* id
        +char* name
        +char* original_path
        +gint64 deleted_at
        +gint64 size
        +gboolean is_dir
    }
    class FmScan {
        +FmDirNode* root
        +GPtrArray* all
        +FmTrie* name_trie
        +GHashTable* by_name
        +guint8* sa_text
        +gint32* sa
        +gint32* sa_starts
        +int n_files
        +int n_dirs
        +gboolean truncated
        +fm_scan(root, show_hidden, limit, cancel) FmScan*
        +fm_scan_search(criteria) GPtrArray*
        +fm_scan_largest(n) GPtrArray*
        +fm_scan_by_type() GPtrArray*
    }
    class FmCriteria {
        +char* name
        +FmMatch match
        +char** extensions
        +FmKind kind
        +gint64 min_size
        +gint64 max_size
        +gint64 modified_after
        +gint64 modified_before
    }
    class FmHistory {
        +char* current
        +FmStack back
        +FmStack forward
        +FmLru* recent
        +fm_history_visit(path)
        +fm_history_back() char*
        +fm_history_forward() char*
    }
    class FmStack {
        +fm_stack_push(text)
        +fm_stack_pop() char*
        +fm_stack_peek() char*
    }
    class FmRing {
        +int capacity
        +fm_ring_push(item)
        +fm_ring_pop() gpointer
        +fm_ring_peek() gpointer
    }
    class FmTrie {
        +fm_trie_insert(word, value)
        +fm_trie_starts_with(prefix) GPtrArray*
    }
    class FmDirNode {
        +char* name
        +char* path
        +gint64 size
        +FmDirNode* parent
        +GPtrArray* children
    }
    class FmLru {
        +fm_lru_touch(key)
        +fm_lru_items() GPtrArray*
    }
    class FmHeap {
        +fm_heap_offer(item)
        +fm_heap_take_sorted() GPtrArray*
    }
    class FmWindow {
        +GtkWindow* window
        +FmOps* ops
        +FmHistory* history
        +GListStore* store
        +char** clipboard
        +fm_window_navigate(path)
        +fm_window_refresh()
        +fm_window_show_path(path)
    }
    class Dialogs {
        +fm_editor_open(win, path)
        +fm_properties_open(win, path)
        +fm_search_open(win)
        +fm_tree_view_open(win, root)
        +fm_recycle_bin_open(win)
    }
    class GTask {
        +run in thread
        +cancel with GCancellable
    }
    class SuffixArray {
        +fm_suffix_array(text, n) gint32*
        +fm_suffix_range(text, sa, n, pattern) count
    }
    class FmFinder {
        +guint8* x
        +gssize ell
        +gssize period
        +gssize rare
        +fm_finder_find(text, n, from) gssize
        +fm_file_find_text(path) FmTextHit
    }
    class Huffman {
        +fm_huffman_compress(path) char*
        +fm_huffman_extract(path) char*
    }
    class FmHuffStats {
        +gint64 original_size
        +gint64 packed_size
        +double bits_per_byte
        +GPtrArray* codes
    }
    class FmDiff {
        +char** a
        +char** b
        +GArray* lines
        +gint32 same
        +gint32 removed
        +gint32 added
        +fm_diff_files(a, b) FmDiff*
    }

    FmOps o-- FmRecycleBin
    FmOps *-- FmRing
    FmRing o-- FmAction
    FmOps ..> FmFileInfo : creates
    FmRecycleBin *-- FmBinEntry
    FmScan *-- FmDirNode
    FmScan *-- FmTrie
    FmScan ..> FmCriteria : uses
    FmScan ..> FmHeap : largest files
    FmDirNode o-- FmDirNode : children
    FmHistory *-- FmStack
    FmHistory *-- FmLru
    FmWindow --> FmOps
    FmWindow --> FmHistory
    FmWindow ..> Dialogs
    FmWindow ..> GTask
    Dialogs --> FmScan
    Dialogs ..> GTask
    FmScan ..> SuffixArray : contains search
    Dialogs ..> FmFinder : text inside files
    Dialogs ..> FmDiff : compare window
    FmWindow ..> Huffman : compress / extract
    Huffman ..> FmHuffStats : creates
```

## 6. Flowchart: overall program flow

```mermaid
flowchart TD
    A([Start: filemanager.exe]) --> B[gtk_application_new, apply CSS theme]
    B --> C[Open Recycle Bin store<br/>load index.ini]
    C --> D{Folder given on<br/>command line?}
    D -- Yes --> E[Start folder = that folder]
    D -- No --> F{Last folder in settings.ini<br/>and still exists?}
    F -- Yes --> G[Start folder = last folder]
    F -- No --> H[Start folder = Home]
    E & G & H --> I[Show main window, list start folder,<br/>watch it with GFileMonitor]
    I --> J[/GTK main loop waits for user action/]
    J --> K{Action}
    K -- Navigate --> L[Push current folder on Back stack<br/>list new folder]
    K -- New / Rename --> M{Name valid and<br/>not taken?}
    M -- No --> M1[Show error in the name box] --> J
    M -- Yes --> M2[Change disk, push FmAction on undo ring]
    K -- Copy / Cut --> N[Remember selected paths]
    K -- Paste --> O[Copy or move in a GTask thread]
    K -- Delete --> P{User confirms?}
    P -- No --> J
    P -- Yes --> P1[Move items into Recycle Bin<br/>push FmAction on undo ring]
    K -- Undo --> Q[Pop last FmAction, reverse it]
    K -- Search / Tree View --> R[Scan folder in a GTask thread,<br/>build tree + indexes, show results]
    K -- Close --> S[Save window size and last folder<br/>to settings.ini]
    L & M2 & N & O & P1 & Q & R --> T[Refresh list and status bar]
    T --> J
    S --> Z([End])
```

## 7. Flowchart: paste (copy / move)

```mermaid
flowchart TD
    A([Paste pressed]) --> B{Clipboard has<br/>paths that still exist?}
    B -- No --> B1[Clear clipboard] --> Z([Done])
    B -- Yes --> C{Cut or Copy?}
    C -- Cut --> D[Clear clipboard]
    D --> E[Next source]
    C -- Copy --> E
    E --> F{Folder pasted<br/>into itself?}
    F -- Yes --> F1[Add error message] --> K
    F -- No --> G{Same folder and Cut?}
    G -- Yes --> K
    G -- No --> H["fm_unique_path: pick a free name<br/>(report.txt → report (2).txt if taken)"]
    H --> I{Copy or Move}
    I -- Copy --> I1[fm_copy_tree<br/>iterative, removes partial copy on error]
    I -- Move --> I2[g_rename, or copy + delete<br/>when it is another drive]
    I1 & I2 --> J{Succeeded?}
    J -- No --> F1
    J -- Yes --> J1[Remember new path]
    J1 --> K{More sources?}
    K -- Yes --> E
    K -- No --> L{Anything changed?}
    L -- Yes --> L1[Push one FmAction on undo ring]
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
    B -- Yes --> C[Read filters into FmCriteria]
    C --> D{Scan for this folder<br/>already in memory?}
    D -- Yes --> H
    D -- No --> E[GTask thread: iterative DFS with a stack]
    E --> F[For each entry: new FmDirNode<br/>under its parent, add to list]
    F --> G{Stopped or<br/>1,000,000 items?}
    G -- No --> E
    G -- Yes --> G1[Walk the list backwards:<br/>folder sizes bottom-up]
    G1 --> G2[Build indexes: trie, name table,<br/>suffix array with SA-IS]
    G2 --> H{Choose candidate set}
    H -- "Starts with" --> H1[Trie prefix lookup]
    H -- "Exact name" --> H2[Hash table lookup]
    H -- "Contains" --> H4[Suffix array:<br/>2 binary searches]
    H -- "No name" --> H3[All items]
    H1 & H2 & H3 & H4 --> I[Filter by type, extension, size, date]
    I --> K{Containing text given?}
    K -- No --> J[Show in table with count and time]
    K -- Yes --> L[GTask thread: for each file,<br/>map it and run Two-Way + rare-byte skip]
    L --> M[Keep files that contain it,<br/>with line number and preview]
    M --> J
    J --> Z
```

## 9. Sequence diagram: delete and undo

```mermaid
sequenceDiagram
    actor User
    participant MW as window.c
    participant T as GTask (thread)
    participant OPS as fsops.c
    participant BIN as recyclebin.c
    participant FS as File system

    User->>MW: Select items, press Delete
    MW->>User: "Move to the Recycle Bin?"
    User->>MW: Yes
    MW->>T: g_task_run_in_thread(OP_DELETE)
    T->>OPS: fm_delete(paths)
    loop each path
        OPS->>BIN: fm_bin_delete(path)
        BIN->>FS: move item into bin/<id>
        BIN->>BIN: add FmBinEntry, save index.ini
        BIN-->>OPS: id
    end
    OPS->>OPS: push FmAction(DELETE, ids) on undo ring
    OPS-->>T: count, errors
    T-->>MW: finished (main thread)
    MW->>MW: refresh list, update status bar

    User->>MW: Ctrl+Z
    MW->>T: g_task_run_in_thread(OP_UNDO)
    T->>OPS: fm_undo()
    OPS->>OPS: pop FmAction
    OPS->>BIN: fm_bin_restore(id) for each id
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
    participant SD as Search window
    participant T as GTask (thread)
    participant SC as scan.c
    participant FS as File system
    participant MW as Main window

    User->>SD: Enter filters, press Search
    alt no scan yet or folder changed
        SD->>T: run fm_scan(root)
        loop iterative DFS
            T->>FS: g_file_enumerate_children(folder)
            FS-->>T: entries
            T->>SC: add FmDirNode to tree
            T-->>SD: progress(count)
        end
        SC->>SC: sizes bottom-up
        T-->>SD: finished(FmScan)
    end
    SD->>SC: fm_scan_search(criteria)
    SC->>SC: suffix array range (contains),<br/>trie (starts with) or hash (exact)
    SC-->>SD: matching FmDirNodes
    opt "Containing" text given
        SD->>T: look inside each matching file
        loop each file
            T->>FS: map the file
            T->>T: Two-Way search (rare-byte skip)
        end
        T-->>SD: files with line number + preview
    end
    SD->>User: results table, count and time
    User->>SD: double-click a result
    SD->>MW: fm_window_show_path(path)
    MW->>MW: open the parent folder, select the item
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
    subgraph Navigation["history.c"]
        S1[FmStack: Back] --- S2[FmStack: Forward]
        L1[FmLru: recent folders]
    end
    subgraph Undo["fsops.c"]
        B1[FmRing of FmActions<br/>max 50, oldest dropped]
    end
    subgraph Index["scan.c (search & tree view)"]
        T1[FmDirNode n-ary tree<br/>bottom-up sizes]
        T2[FmTrie of names<br/>prefix search]
        H1[GHashTable: name → items]
        HP[FmHeap: largest files]
    end
    subgraph Bin["recyclebin.c"]
        H3[GHashTable: id → FmBinEntry]
    end
    subgraph Algo["strsearch.c / huffman.c / textdiff.c"]
        SA[Suffix array of all names<br/>built with SA-IS]
        TW[Two-Way pattern<br/>critical factorization]
        HT[Huffman tree + min-heap]
        DP[LCS table: two rows only<br/>Hirschberg]
    end
```

| Data structure | Where | Why it fits | Cost |
|---|---|---|---|
| Stack (two of them) | `FmHistory` back / forward | Last folder visited is the first one you go back to | push/pop O(1) |
| Ring buffer (bounded stack) | Undo history in `FmOps` | Undo reverses the latest action first; memory stays capped at 50 actions | push/pop O(1), oldest dropped O(1) |
| N-ary tree (`FmDirNode`) | `FmScan.root`, Tree View | A folder hierarchy *is* a tree; folder sizes come from one bottom-up pass | build O(n), sizes O(n) |
| Trie (`FmTrie`) | "Name starts with" search | Walks only the typed prefix, not every file name | insert O(L), lookup O(P + k) |
| Hash table (`GHashTable`) | exact name → items, bin id → entry | Constant-time lookups by key | O(1) average |
| Min-heap (`FmHeap`) | Largest files report | Top-k without sorting everything | O(n log k) |
| LRU cache (`FmLru`, queue + hash table) | Recent folders in Quick access | Keeps the 10 most recent, drops the oldest automatically | O(1) lookup, O(k) reorder |
| Iterative DFS with an explicit stack | Folder scanning, copy, delete | Very deep folders cannot overflow the C call stack | O(n) |
| Suffix array (SA-IS) | "Name contains" search | Every substring of every name is the start of some suffix, so all matches sit together in the sorted array: find the block with binary search | build O(n), search O(m log n + k) |
| Two-Way string matching + rare-byte skip | Text inside files | Linear even on the worst inputs, O(1) extra memory; memchr jumps to the rarest letter so most bytes are never compared | O(n + m) |
| Min-heap + binary tree (Huffman) | Compress / Extract | Greedy: joining the two rarest groups first gives the shortest possible average code | O(n + k log k) |
| Dynamic programming, two rows (Hirschberg) | Compare two text files | Longest common subsequence of the lines without the full n × m table | O(n·m) time, O(n + m) memory |
| Hash table (line → number) | Compare two text files | Compares two lines in O(1) instead of character by character | O(1) average |

## 13. Flowchart: compress and extract (Huffman coding)

```mermaid
flowchart TD
    A([Compress pressed]) --> B[Pass 1: read the file,<br/>count each byte value 0..255]
    B --> C[Put every byte value that appears<br/>into a min-heap, ordered by count]
    C --> D{More than one<br/>group in the heap?}
    D -- Yes --> E[Take the two rarest groups,<br/>join them under a new tree node<br/>count = sum, push it back]
    E --> D
    D -- No --> F[Code of a byte = path from the root:<br/>left = 0, right = 1]
    F --> G[Write header: magic, size, name,<br/>byte counts]
    G --> H[Pass 2: write every byte as its code,<br/>bit by bit]
    H --> I[Show sizes, % saved, code table;<br/>Undo can remove the .huf]
    I --> Z([Done])

    X([Extract pressed]) --> X1{Header says<br/>FMHUF01?}
    X1 -- No --> X2[Error: not made with Compress] --> Z
    X1 -- Yes --> X3[Read the counts, build the<br/>same tree the same way]
    X3 --> X4[Read bits: 0 = left, 1 = right;<br/>at a leaf write that byte, go back to the root]
    X4 --> X5{Got the original size?}
    X5 -- No, file ended --> X6[Error: damaged, delete the half file] --> Z
    X5 -- Yes --> Z
```

## 14. Flowchart: compare two text files (Hirschberg LCS)

```mermaid
flowchart TD
    A([Compare pressed]) --> B[Read both files as text,<br/>split into lines]
    B --> C[Hash table: give equal lines<br/>equal numbers]
    C --> D[Match the common first and last lines<br/>straight away]
    D --> E["hirschberg(A, B)"]
    E --> F{A has 0 or 1 lines?}
    F -- Yes --> G[Trivial: match the line if B has it]
    F -- No --> H[Cut A in the middle]
    H --> I[Forward DP over the top half:<br/>LCS lengths, two rows only]
    I --> J[Backward DP over the bottom half]
    J --> K[k = where the two rows add up the most:<br/>the best path crosses the middle there]
    K --> L["hirschberg(top half, B[..k])<br/>hirschberg(bottom half, B[k..])"]
    L --> E
    G --> M[Matched pairs = the LCS = lines that stayed]
    M --> N[Between two matches: lines only in A are removed,<br/>lines only in B are added]
    N --> O[Show side by side: red removed, green added,<br/>grey filler keeps rows aligned]
    O --> Z([Done])
```

## 15. How the fast search works (suffix array + Two-Way)

```mermaid
flowchart LR
    subgraph Names["Name contains 'port' (suffix array)"]
        N1["All names glued:<br/>report.txt|import.c|photo.jpg|..."] --> N2["Suffix array: every suffix,<br/>sorted (SA-IS, O(n))"]
        N2 --> N3["Binary search: first suffix ≥ 'port'<br/>and first suffix after the 'port...' block"]
        N3 --> N4["Every suffix in the block starts with 'port'<br/>→ map each back to its name"]
    end
    subgraph Text["Text inside files (Two-Way)"]
        T1["Pattern cut at its critical factorization<br/>x = u · v"] --> T2["memchr jumps to the next<br/>rarest byte of the pattern"]
        T2 --> T3["Compare v left to right,<br/>then u right to left"]
        T3 -- mismatch --> T4["Safe shift (never misses a match),<br/>memory for periodic patterns"]
        T4 --> T2
        T3 -- all equal --> T5[Match: line number + preview]
    end
```

Measured on a normal laptop (500,000 file names; a 200 MB text file):

| Task | Old way | Now |
|---|---|---|
| Find the names containing "report" | read all 500,000 names: about 6 ms | suffix array: about 0.0002 ms to find the block, then time proportional to the number of matches |
| Text in a 200 MB file | simple loop: about 120 ms | Two-Way + rare-byte skip: about 20 ms (10 GB/s), the same speed as the C library's tuned `strstr` |
| Worst case: "aaa...ab" in 20 MB of "a" | C library `strstr`: 2,174 ms | Two-Way: 1.4 ms |
