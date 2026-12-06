# File System Directories and File Management

A desktop file manager for Windows, written in **C** with a **GTK 4** interface.
It works on the real files and folders on your computer. You can browse, create, open, edit, rename, copy, move, delete,
restore, search and analyse them, and every risky action can be undone.

On top of what Windows File Explorer does, it has features that Explorer does not have: folder sizes, the biggest
files on a drive, space used per file type, very fast search by name, search for words *inside* files with the line
they are on, compressing files with an algorithm written from scratch, and comparing two text files side by side.

This README is written so that **someone who has never programmed** can follow it. Part 1 shows how to set the app up and use it.
Part 2 explains, feature by feature, **which data structure or algorithm is behind it, how it works step by step, and why
it was chosen**, with small worked examples.

<!-- docs -->
![Main window](docs/screenshots/main-window.png)
<!-- /docs -->

---

## Contents

- [Features at a glance](#features-at-a-glance)
- [Setup](#setup)
- [How to use](#how-to-use)
- [Part 2: how it works inside](#part-2-how-it-works-inside)
  - [A few words you will see](#a-few-words-you-will-see)
  - [How we measure "fast"](#how-we-measure-fast)
  - [Features a normal file explorer does not have](#features-a-normal-file-explorer-does-not-have)
    1. [Find names that contain a word: suffix array (SA-IS)](#1-find-names-that-contain-a-word-suffix-array-built-with-sa-is)
    2. [Find words inside files: Two-Way search + rare-byte skip](#2-find-words-inside-files-two-way-string-matching--rare-byte-skip)
    3. ["Starts with" and "exact name" search: trie and hash table](#3-starts-with-and-exact-name-search-trie-and-hash-table)
    4. [Compress and extract: Huffman coding](#4-compress-and-extract-huffman-coding)
    5. [Compare two text files: LCS with Hirschberg's algorithm](#5-compare-two-text-files-longest-common-subsequence-with-hirschbergs-algorithm)
    6. [Folder sizes: a tree, added up from the bottom](#6-folder-sizes-in-tree-view-an-n-ary-tree-added-up-from-the-bottom)
    7. [The 50 largest files: min-heap](#7-the-50-largest-files-a-min-heap)
    8. [Space used per file type: hash table](#8-space-used-per-file-type-a-hash-table)
  - [Everyday features and what is behind them](#everyday-features-and-what-is-behind-them)
  - [Summary table](#summary-table)
- [Project structure](#project-structure)
- [Notes](#notes)

---

## Features at a glance

| Area | What you can do |
|---|---|
| **Files** | Create a file, open and edit text files in the built-in editor, open any file in its Windows app, rename, copy, move, delete |
| **Folders** | Create folders and folders inside folders, rename, copy, move and delete whole folders |
| **Navigation** | Folder tree of all drives, Quick access (Home, Desktop, Documents, Downloads, drives, recent folders), Back / Forward / Up, type any path in the path box |
| **Listing** | Name, size, type, date modified and date created for every item, sort by any column, folders kept on top, instant filter box |
| **Search** | Search a folder and all its sub-folders by name (contains / starts with / exact), extension, files or folders only, size range, date range, and **text inside the files** (shows the line it was found on) |
| **Compress / Extract** | Make files smaller with Huffman coding (`report.txt` → `report.txt.huf`) and get the original back. Shows how much was saved and the code of every byte |
| **Compare** | Compare two text files side by side: removed lines in red, added lines in green, jump from change to change |
| **Tree view** | The full folder tree with the size of every folder and its % of the parent, the 50 largest files, and space used per file type |
| **File size** | Size of any file, and the total size and file/folder count of any folder (Properties) |
| **Recycle Bin** | Deleted items go to the app's own Recycle Bin. Restore them to where they were, delete them permanently, or empty the bin |
| **Undo** | Ctrl+Z undoes the last create, rename, copy, move, delete, compress or extract. Up to 50 steps |
| **Safety** | Name checks (Windows' forbidden characters and reserved names), no overwriting (`report.txt` becomes `report (2).txt`), confirmation before deleting, read-only and hidden attributes, clear error messages |
| **Comfort** | Right-click menus, keyboard shortcuts (F1 lists them), auto-refresh when files change outside the app, long operations run in the background so the window never freezes, remembers window size and last folder |

<!-- docs -->
| Search | Tree view |
|---|---|
| ![Search](docs/screenshots/search.png) | ![Tree view](docs/screenshots/tree-view.png) |
| **Recycle Bin** | **Properties** |
| ![Recycle Bin](docs/screenshots/recycle-bin.png) | ![Properties](docs/screenshots/properties.png) |
| **Compress** | **Compare two files** |
| ![Compress](docs/screenshots/compress.png) | ![Compare](docs/screenshots/compare.png) |
| **Search text inside files** | |
| ![Search text](docs/screenshots/search-text.png) | |
<!-- /docs -->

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

### If the app does not open
- **Unzip first, to a normal folder** such as `C:\file-management-system`. Do not run it from inside the zip, or from the
  folder of a chat app (WhatsApp, Telegram...) that the zip was received in.
- **"The publisher could not be verified" / "Windows protected your PC"**: Windows shows this for every program that was
  downloaded and has no paid signature. Click **Run** (or **More info → Run anyway**). To stop the question: before unzipping,
  right-click the zip → **Properties** → tick **Unblock** → OK.
- **Graphics card problems cannot stop it from opening**: the app draws its window with Cairo, on the processor, and
  never starts Vulkan or OpenGL. (On some laptops with two graphics chips the Vulkan driver hangs, and the window would
  never appear.) If the window has not appeared after 20 seconds anyway, the app says so instead of hanging silently.
- **Everything the app has trouble with is written to** `%LOCALAPPDATA%\FileManagerC\app.log`
  (paste that into the Explorer address bar to open it). Each start adds a line, the window adds a line when it
  appears, and any error, crash or stuck start is written there. Send this file if something still goes wrong.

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

# Part 2: how it works inside

## A few words you will see

| Word | Plain meaning |
|---|---|
| **Data structure** | A way of arranging information in memory so that a certain job becomes quick. A pile of plates, a dictionary sorted A-Z, a family tree: all are data structures. |
| **Algorithm** | A precise recipe of steps that solves a problem, like the steps of long division. The computer follows it exactly. |
| **Byte** | The smallest unit of a file. One letter of plain English text is one byte. A file of 1 MB is about one million bytes. |
| **Memory (RAM)** | The computer's short-term working space. Very fast, but limited, and emptied when the program closes. |
| **Disk** | Where files live permanently. Much slower than memory. |
| **String** | A piece of text, like a file name `report.txt` or a line of a file. |
| **Pattern** | The word you are searching for. |
| **Index** | Extra information built once so that later questions are answered quickly, like the index at the back of a book. |
| **Background thread** | A second worker inside the program. Long jobs run there, so the window stays responsive while they work. |

## How we measure "fast"

Computer scientists describe speed with **Big-O notation**. It does not count seconds (those depend on the computer).
It answers: *"if the amount of data grows, how much more work is there?"* Letters stand for amounts:
**n** = how many items (or how many bytes of text), **m** = the length of the word you search for, **k** = how many answers there are.

| Notation | Name | What it means, with 1,000,000 items |
|---|---|---|
| **O(1)** | constant | The same tiny amount of work no matter how much data. Like opening a book at a bookmark. |
| **O(log n)** | logarithmic | About 20 steps for a million items. Like finding a name in a phone book by opening it in the middle, then the middle of the correct half, and so on. Each step throws away half. |
| **O(n)** | linear | About a million steps: look at everything once. Like reading every page of the book. |
| **O(n log n)** | | About 20 million steps. What a good general sort needs. |
| **O(n·m)** | quadratic | A million × a thousand = a billion steps. Gets slow quickly. Many "simple" methods are secretly like this. |

The whole point of the algorithms below is to replace a slow kind of work with a faster one.

---

## Features a normal file explorer does not have

### 1. Find names that contain a word: suffix array (built with SA-IS)

**What you see.** In **Search**, type part of a name (for example `port`) with *Name contains*. Every file and folder
under the chosen folder whose name contains `port` (like `report.txt`, `Passport.pdf`, `portfolio`) appears almost at once,
even among hundreds of thousands of names.

**Why Explorer is different.** Windows Explorer's search goes through the disk (or the Windows Search index, which only
covers some folders) and fills its results slowly. This app reads the folder tree **once**, keeps it in memory, and builds its
own index, so each search after that is close to instant.

#### The slow, simple way
Take every name and check whether `port` is inside it. With 500,000 names that is 500,000 checks for *every* search,
about **6 ms** each time on a normal laptop. Fine once, but it grows with every name added.

#### The idea: a suffix array
A **suffix** is what is left of a word when you cut letters off the front. The suffixes of `banana` are:

```
banana
 anana
  nana
   ana
    na
     a
```

Now **sort** them alphabetically, like a dictionary:

```
a
ana
anana
banana
na
nana
```

Look what happened: **every suffix that starts with `an` sits together in one block** (`ana`, `anana`). And a suffix that
*starts* with `an` means the word *contains* `an` at that spot. So the question "which words contain `an`?" turns into
"where is the block of suffixes starting with `an`?". In a sorted list, that block is found the way you find a word in a
dictionary: open in the middle, decide whether to go left or right, repeat. That is **binary search**, O(log n).

The sorted list is not stored as text (that would take huge memory). It is stored as a list of **positions**: "the suffix starting
at letter 5, then the one starting at letter 3, ...". That list of numbers is the **suffix array**.

#### Doing it for every name at once
All names are glued together into one long text, with a separator character between them that can never appear in a file name
(shown here as `|`):

```
report.txt|notes.txt|passport.pdf|...
```

The app builds the suffix array of that whole text once. A search for `port` then does:

1. **Two binary searches** find the first and the last suffix that start with `port`. Everything in between is a match.
   For 500,000 names this takes about **0.0002 ms** (thirty thousand times faster than the simple way).
2. Each match is a position in the long text. A second, tiny binary search over "where does each name start" turns the position back into
   **which name** it belongs to.
3. A name like `report_export.txt` contains `port` twice, so the app keeps a "seen" mark per name and lists each name only once.
4. The other filters (extension, size, dates, files/folders only) are applied, and the results are shown.

Upper and lower case do not matter, because all names are stored in lower case for the index.

#### Building the suffix array quickly: SA-IS
Sorting all suffixes the normal way would compare long pieces of text over and over: slow and memory hungry.
The app uses **SA-IS** ("Suffix Array by Induced Sorting", Nong, Zhang and Chan, 2009), one of the fastest known methods.
It builds the suffix array in **O(n)**: time proportional to the length of the text. In plain words:

1. Each position is labelled **S** ("its suffix is Smaller than the next one") or **L** ("Larger"), by one walk from the end of
   the text to the start.
2. A few special positions, called **LMS** (an S right after an L), are picked. There are at most half as many of them as letters.
3. Only those special suffixes are put into roughly the right place, into "buckets" by their first letter
   (all suffixes starting with `a` in the `a` bucket, and so on, like sorting mail into pigeonholes).
4. Two sweeps over the array then **"induce"** the position of every other suffix: once you know where a suffix belongs,
   the suffix that is one letter longer can be placed right away, the way knowing where *"anana"* goes tells you where *"banana"* goes
   inside the `b` bucket.
5. If some special pieces look identical, the algorithm solves a smaller version of the same problem (at most half the size) and repeats.
   Each round is half as big as the last, so the total work stays proportional to n.

For 500,000 names (7.8 MB of text) the whole index is built in about **0.3 seconds**, in the background, once per search window.

**Cost:** build O(n) once; each search O(m log n + k), where m is the length of the word typed and k the number of results.

**Code:** `fm_suffix_array` and `fm_suffix_range` in [`src/strsearch.c`](src/strsearch.c); used by the "contains" search in [`src/scan.c`](src/scan.c).

---

### 2. Find words inside files: Two-Way string matching + rare-byte skip

**What you see.** In **Search**, type words in **Containing**. The app opens every file that matches the other filters and lists those
that contain the words, with the **line number** and the **line itself** in a "Found text" column (and how many times they appear).
The status bar shows how long it took, in milliseconds.

**Why Explorer is different.** Explorer can only find words inside files in folders that Windows has indexed in advance, and it never
tells you *where* in the file the word is. This app reads the files right now, in any folder, and shows the line.

#### The simple way, and why it can be terrible
Put the word under the start of the text and compare letter by letter. If a letter differs, slide the word one place to the right and
start comparing again from its first letter.

Usually that is fine. But look at this case: the text is 20 million letters `a`, and the word is 1,999 `a`s followed by a `b`.
At every one of the 20 million positions, the simple method compares almost 2,000 letters before it meets the mismatching `b`.
That is **40 billion comparisons**. The C language's own `strstr` function took **2,174 ms** on this test.

#### Step 1: the rare-byte skip
Most of a file never needs to be compared at all. The app looks at the word and picks its **rarest letter**, using a fixed table of
how common each character is in ordinary text (spaces and `e` are very common, `q` and `z` are rare). Then it uses `memchr`,
a function of the C library that jumps through memory looking for one byte, checking 16 or 32 bytes at a time with special processor
instructions. The word can only match where its rarest letter lines up, so the app jumps straight from one such place to the next.

Example: searching for `quiz` in a long English text. The rarest letter is `q`. The app jumps from `q` to `q` and only checks the word there.
Almost the whole text is skipped.

If the "rare" letter turns out to be everywhere in this particular file, jumping costs more than it saves. The app notices this
(when it is checking many spots but skipping few bytes) and switches the jumping off for that file.

#### Step 2: Two-Way, the check that never goes backwards
At each candidate spot the word is checked with the **Two-Way algorithm** (Crochemore and Perrin, 1991), the same algorithm used inside
the GNU C library. Its promise: **at most about 2n comparisons for a text of n letters, whatever the word and the text**, and it needs
no extra memory apart from a few numbers.

How it works, in plain steps:

1. **Before searching**, the word is cut into two parts, a left part and a right part, at a carefully chosen point called the
   **critical factorization**. The cut is chosen so that the right part has no "repeating" structure that could fool the search.
   The algorithm also works out the word's **period**: the smallest shift after which the word lines up with itself
   (`abcabc` has period 3; `abcd` has period 4).
2. **While searching**, at each spot it first compares the **right part from left to right**.
   If a letter differs after matching some letters, it can safely slide the word forward by *that many letters + 1* at once,
   because the cut guarantees no match was skipped.
3. If the right part matches fully, it compares the **left part from right to left**. If that fails, it slides the word forward by its
   **period**, the largest jump that cannot miss a match.
4. For repetitive words (like `aaaa...ab`), it **remembers** how much of the word is already known to match after a slide,
   so it never compares the same letters twice.

On the test above (20 MB of `a`, the `aaa...ab` word) Two-Way needs **1.4 ms** instead of 2,174 ms.
On ordinary text (a 200 MB file) the app searches about **10 GB per second**: as fast as the C library's tuned `strstr`,
and about 6 times faster than the simple loop.

#### Other details
- Upper and lower case of A-Z do not matter (both the word and the text are compared in lower case).
- Each file is **mapped into memory** (Windows loads only the parts that are read), so even very large files are searched without copying them.
- Files that look binary (a zero byte in the first 8 KB, like pictures and programs) are skipped.
- The line number is found by counting line breaks before the first match. Matches are counted up to 9,999.
- The search runs in a background thread and can be cancelled. The window stays usable.

**Cost:** O(n + m) for a text of n letters and a word of m letters, in the worst case. O(1) extra memory.

**Code:** `fm_finder_new`, `fm_finder_find` and `fm_file_find_text` in [`src/strsearch.c`](src/strsearch.c).

---

### 3. "Starts with" and "exact name" search: trie and hash table

**What you see.** Next to the name box in Search you can choose *contains*, *starts with* or *is exactly*. Explorer has no such choice.

#### Starts with: a trie (prefix tree)
A **trie** stores words letter by letter in a tree. All words that start the same way share the same path from the top.
For the names `read.me`, `recipe.txt` and `report.txt`:

```
(start)
  └─ r
     └─ e
        ├─ a ─ d ─ . ─ m ─ e                 → read.me
        ├─ c ─ i ─ p ─ e ─ . ─ t ─ x ─ t     → recipe.txt
        └─ p ─ o ─ r ─ t ─ . ─ t ─ x ─ t     → report.txt
```

To find every name that starts with `rep`, the app walks `r` → `e` → `p` (three steps, whatever the number of files) and then collects
everything below that point. It never looks at names that start differently.

**Cost:** O(P + k): P = letters typed, k = results. Code: `FmTrie` in [`src/ds.c`](src/ds.c).

#### Exact name: a hash table
A **hash table** is like a cloakroom with numbered hooks. A small calculation (the **hash**) turns any name into a hook number.
To store a name, compute its number and hang it on that hook. To find it later, compute the number again and go straight to that hook.
No searching is needed, so the cost is **O(1)** on average, whether there are ten names or a million.
The app keeps a table "lower-case name → every item with that name".

---

### 4. Compress and extract: Huffman coding

**What you see.** Select one or more files and press **Compress**. Each file `name` becomes `name.huf`, usually smaller.
A window shows the size before and after, the percentage saved, the average number of **bits per byte**, and a table with the
**code** given to every byte. Select a `.huf` file and press **Extract** to get the original back, identical to the last byte.
Both can be undone with Ctrl+Z.

**Why Explorer is different.** Explorer can make ZIP files, but it never shows how. Here the compression algorithm is written
from scratch inside the app, and the result window shows exactly what it did.

#### The idea: short codes for common letters
Inside a computer every byte normally takes **8 bits** (8 zeros and ones), whether it is the very common `e` or the rare `z`.
**Huffman coding** (David Huffman, 1952) gives **short codes to common bytes and longer codes to rare ones**, like Morse code,
where the common `E` is a single dot. The file is then written with these codes, so it takes fewer bits in total.

#### Worked example: `BANANA`
1. **Count** each letter: `A` = 3, `N` = 2, `B` = 1.
2. Put each letter in a pile, with its count. Repeatedly take the **two smallest piles** and join them into one, whose count is the sum:
   - smallest are `B`(1) and `N`(2) → join into `BN`(3)
   - now `A`(3) and `BN`(3) → join into `ABN`(6). One pile left: done.
3. The joins form a tree. Write **0** for one branch and **1** for the other, and read each letter's path from the top:

```
          ABN (6)
         0/    \1
       A (3)   BN (3)
              0/    \1
            B (1)   N (2)

A = 0      B = 10      N = 11
```

4. `BANANA` = `10 0 11 0 11 0` = **9 bits**, instead of 6 × 8 = **48 bits**. That is 1.5 bits per letter instead of 8.

Why can the codes be read back without spaces between them? Because **no code is the start of another code**
(`0` is not the start of `10` or `11`). Reading `100110110` from the left there is only one way to split it: `10|0|11|0|11|0`.

Why does "join the two smallest" give the best possible codes? Because the rarest bytes end up deepest in the tree (longest codes)
and the common ones near the top (shortest codes). Huffman proved no other prefix code can use fewer bits. This kind of algorithm,
which always takes the choice that looks best right now and is proven to end with the best total, is called a **greedy algorithm**.

#### How the app does it
- **Counting:** one pass over the file, in chunks of 64 KB, counts how often each of the 256 possible bytes appears.
- **Picking the two smallest piles:** a **min-heap** (see feature 7), a structure that always hands out its smallest item quickly.
  When two piles have the same count, the one created first is taken first, so the same file always gives the same tree.
- **Writing:** a second pass replaces every byte by its code and packs the bits tightly into bytes.
- **The `.huf` file** starts with a short header: a "magic" label `FMHUF01` (so the app can tell its own files from others),
  the original size, the original file name, and the **count of every byte**. Extract reads the counts, builds **the very same tree**,
  then walks it bit by bit: 0 = go left, 1 = go right, and at a leaf write that byte and start again from the top.
- If anything goes wrong (or you cancel), the half-written file is deleted. Extract refuses files that are not real `.huf` files or are damaged.
- The output never overwrites anything: if `name.huf` exists, it becomes `name (2).huf`.

**Good to know:** text, CSV, code and log files usually shrink a lot. Photos, videos, ZIP files and PDFs are already compressed,
so they hardly shrink (the app tells you). Very tiny files can even grow a little, because the header with the counts takes space.

**Cost:** O(n + k log k): one pass over the n bytes, plus building the tree from k different bytes (k is at most 256).

**Code:** [`src/huffman.c`](src/huffman.c).

---

### 5. Compare two text files: Longest Common Subsequence with Hirschberg's algorithm

**What you see.** Select two text files and press **Compare** (Ctrl+D). They appear side by side: lines only in the first file
are **red** (removed), lines only in the second are **green** (added), and the rest are the same. **Previous / Next change** jump
between differences, and **Swap sides** exchanges the two files. A summary says how many lines are the same, removed and added.

**Why Explorer is different.** Explorer cannot compare files at all.

#### The idea: what do the two files have in common?
Take two shopping lists:

| File A | File B |
|---|---|
| milk | milk |
| eggs | bread |
| bread | jam |
| butter | butter |

The longest list of lines that appears in **both, in the same order** (not necessarily next to each other) is
`milk, bread, butter`. This is the **Longest Common Subsequence (LCS)**. Once we have it, everything else is a difference:
`eggs` is in A only (removed), `jam` is in B only (added). Keeping the common part as long as possible makes the list of changes as short as possible.

#### Finding the LCS with a table (dynamic programming)
**Dynamic programming** means solving a big problem by first solving small pieces of it, writing their answers in a table,
and building bigger answers from smaller ones, so nothing is worked out twice.

Make a table: rows are the lines of A, columns are the lines of B. Each cell holds "the LCS length of A up to this row and B up to this column".
The rule for each cell:

- if the two lines are **the same**: the cell = the cell diagonally up-left **+ 1**
- otherwise: the cell = the **larger** of the cell above and the cell to the left

|  | (start) | milk | bread | jam | butter |
|---|---|---|---|---|---|
| (start) | 0 | 0 | 0 | 0 | 0 |
| **milk** | 0 | **1** | 1 | 1 | 1 |
| **eggs** | 0 | 1 | 1 | 1 | 1 |
| **bread** | 0 | 1 | **2** | 2 | 2 |
| **butter** | 0 | 1 | 2 | 2 | **3** |

The bottom-right cell says the LCS has **3** lines. Walking back from that corner (diagonal steps where lines are equal) recovers
*which* lines: milk, bread, butter.

#### The memory problem, and Hirschberg's fix
The table has (lines of A) × (lines of B) cells. Two files of 10,000 lines need **100 million cells, about 400 MB** of memory.
Two files of 50,000 lines would need 10 GB. Too much.

**Hirschberg's algorithm** (1975) gets the same answer with **only two rows** of the table in memory at a time
(about 80 KB for 10,000 lines). It uses **divide and conquer**: split the problem in half, solve each half the same way, combine.

1. Cut file A in the middle.
2. Fill the table for the **top half of A** against all of B, top to bottom, keeping only the last row.
   This gives, for every position in B, the LCS length of "top half of A" with "B up to here".
3. Do the same for the **bottom half of A**, **backwards** (from the end of both files), keeping only the last row.
4. Add the two rows together, position by position. The position with the biggest sum is where the best common subsequence
   **crosses from the top half to the bottom half**. That tells us how to split B.
5. Now there are two smaller, independent problems: (top of A, left part of B) and (bottom of A, right part of B).
   Solve each the same way, until the pieces are a single line.

The work is still about (lines of A) × (lines of B) steps, but the memory drops from that product to just the two lengths added.

#### Extra speed-ups in the app
- **Lines become numbers.** Comparing two long lines letter by letter is slow. Each different line gets a number, using a hash table
  (see feature 3): the first time a line is seen it gets the next number, and identical lines get the same number. After that,
  comparing two lines is comparing two numbers.
- **Same start and end are skipped.** Lines that are identical at the start and at the end of both files are matched immediately,
  so only the changed middle goes through the table. When you edit a few lines of a big file, this makes the comparison almost instant.
- The comparison runs in the background. If both files are huge *and* very different (more than 2 billion table cells), the app
  says so instead of working for minutes.

**Cost:** O(n·m) time, O(n + m) memory, for files of n and m lines.

**Code:** [`src/textdiff.c`](src/textdiff.c).

---

### 6. Folder sizes in Tree View: an n-ary tree, added up from the bottom

**What you see.** **Tree View** (Ctrl+T) shows the whole folder as a tree you can open. Every folder shows its **total size**
(everything inside it, at every depth), how many files and folders it contains, and a **bar with its % of the parent folder**.
Biggest first. This tells you at a glance where your disk space went.

**Why Explorer is different.** Explorer shows sizes for files only. For a folder's size you must open its Properties, one folder at a time.

#### The data structure: a tree
A folder structure *is* a tree: the chosen folder is the **root**, the folders and files inside are its **children**, and so on.
Each folder can have any number of children, so it is called an **n-ary tree**. In the app every node remembers its name, path,
size, date, its parent, and its list of children.

#### Step 1: reading the folders without recursion (iterative depth-first search)
To read every folder, the app keeps a **to-do pile** of folders (a **stack**):

1. Put the starting folder on the pile.
2. Take the top folder off the pile and list what is inside it. Add each item to the tree.
   Every sub-folder found is put **on the pile** to be read later.
3. Repeat until the pile is empty.

This is a **depth-first search (DFS)**. The usual textbook version calls itself for each sub-folder (**recursion**), but every such
call uses a little of a small, fixed memory area (the "call stack"). A very deep folder tree could fill it up and crash the program.
Keeping the pile as an ordinary list in memory has no such limit. The same safe method is used to **copy** and **delete** whole folders.

While scanning, folders you are not allowed to open are skipped, shortcuts (links) are not followed (so a link pointing back up cannot cause an
endless loop), and the scan stops after 1,000,000 items so that pointing it at a whole drive stays responsive.

#### Step 2: adding sizes from the bottom up
A folder's size is the sum of its children's sizes, and a child folder's size is again the sum of *its* children. So sizes must be
added **from the leaves up to the root**.

Every item was added to a list *after* its parent (a folder is read before what is inside it). So walking that list **backwards** is
guaranteed to reach every child before its parent: each item adds its size (and its file and folder counts) to its parent's total.
One backwards pass finishes everything:

```
Projects            → 1.3 MB   (= 1.2 MB + 0.1 MB)
├── app             → 1.2 MB   (= 1.0 MB + 0.2 MB)
│   ├── video.mp4      1.0 MB
│   └── code.c         0.2 MB
└── notes.txt          0.1 MB
```

**Cost:** O(n) for n items: each item is read once and added once.

**Code:** `fm_scan` in [`src/scan.c`](src/scan.c), `FmDirNode` in [`src/ds.c`](src/ds.c).

---

### 7. The 50 largest files: a min-heap

**What you see.** Tree View has a **Largest files** tab with the 50 biggest files anywhere under the folder, biggest first.
Double-click one to go to it.

**Why Explorer is different.** Explorer has no such list.

#### The simple way
Sort *all* files by size and take the first 50. With a million files that sorts a million items to keep 50: about 20 million steps.

#### The idea: a club with 50 seats
Imagine a club that only admits the 50 biggest files seen so far. The **smallest** member always sits by the door.
Each new file is compared with that one smallest member:

- if the new file is smaller, it is turned away at once (one comparison);
- if it is bigger, the smallest member leaves, the new file comes in, and the members shuffle so the new smallest is by the door.

A **min-heap** is exactly this club. It is a tree, stored in a plain list, where **every parent is smaller than its children**,
so the smallest item is always at the very top. Adding or removing an item only needs a few swaps along one path of the tree
(about 6 for 50 items, because log₂ 50 ≈ 6), not a full re-sort.

At the end, the 50 members are taken out of the heap and put in order, biggest first.

**Cost:** O(n log k) for n files and k = 50 kept, instead of O(n log n) for sorting everything.
The same heap is used by Huffman coding (feature 4) to pick the two smallest piles.

**Code:** `FmHeap` in [`src/ds.c`](src/ds.c), `fm_scan_largest` in [`src/scan.c`](src/scan.c).

---

### 8. Space used per file type: a hash table

**What you see.** Tree View has a **Space by type** tab: for each extension (`.mp4`, `.pdf`, `.txt`, "(no extension)") the total size,
the number of files, and a bar. Biggest first. It answers questions like "how much of my disk is videos?".

**Why Explorer is different.** Explorer has no such summary.

#### How it works
The app goes through every file once. For each one it takes the extension and looks it up in a **hash table** (the cloakroom
from feature 3): "extension → running total of size and count". If the extension is not there yet, a new entry starts at zero.
Then the file's size is added and the count goes up by one. Each lookup is O(1), so the whole pass is O(n).
At the end the (few) totals are sorted, biggest first.

**Cost:** O(n + t log t) for n files and t different extensions.

**Code:** `fm_scan_by_type` in [`src/scan.c`](src/scan.c).

---

## Everyday features and what is behind them

These features exist in any file manager, but here each one is built on a data structure written by hand in
[`src/ds.c`](src/ds.c), so it is quick and predictable.

### Back and Forward: two stacks
A **stack** is a pile of plates: you can only put a plate on top (**push**) or take the top one off (**pop**).
The last one in is the first one out.

The app keeps two piles, exactly like a web browser:

- When you open a new folder, the folder you were in is pushed onto the **Back** pile, and the **Forward** pile is emptied.
- **Back** pops the top of the Back pile and goes there, pushing the current folder onto the **Forward** pile.
- **Forward** does the opposite.

Example: open `C:` → `Users` → `Docs`. Back pile: `C:`, `Users`. Press Back: you are in `Users`, Forward pile: `Docs`.
Both operations are **O(1)**. Code: `FmStack` in [`src/ds.c`](src/ds.c), [`src/history.c`](src/history.c).

### Undo (up to 50 steps): a ring buffer
Undo is also a stack (the most recent action is undone first), but it must not grow forever. A **ring buffer** is a list of 50 places
arranged in a circle, like a round car park with 50 spaces. New actions go into the next space. When all 50 are full, the newest one
takes the space of the **oldest**, which is forgotten. Nothing needs to be moved or copied, so adding and undoing are **O(1)**,
and memory never grows beyond 50 actions.

Each saved action remembers what is needed to reverse it:

| Action | What Undo does |
|---|---|
| New file / folder, Copy, Compress, Extract | Sends what was created to the Recycle Bin |
| Rename | Renames it back |
| Move | Moves the items back to where they were (with `(2)` if that place was taken meanwhile) |
| Delete | Restores the items from the Recycle Bin |

The Undo button's tooltip tells you what it will undo, e.g. "Undo: Rename 'a.txt' to 'b.txt'".
Code: `FmRing` in [`src/ds.c`](src/ds.c), `fm_undo` in [`src/fsops.c`](src/fsops.c).

### Recent folders in Quick access: an LRU cache
**LRU** means "Least Recently Used". The app remembers the **10** folders you visited most recently. When you visit an 11th,
the one you have not visited for the longest time is dropped. Visiting a folder that is already in the list moves it to the top.

It combines two structures: a **list in order of use** (most recent first) and a **hash table** that says where each folder sits in
that list. Thanks to the hash table, "move this folder to the top" does not need to search the list: it is **O(1)**.
Code: `FmLru` in [`src/ds.c`](src/ds.c).

### The Recycle Bin: a hash table, saved to disk
Deleted items are moved into the app's own folder (`%LOCALAPPDATA%\FileManagerC\RecycleBin`), each under a unique **id**, and listed
in a small file `index.ini` (name, original location, date deleted, size). In memory the entries live in a **hash table** "id → entry",
so restoring or permanently deleting a given item finds it in **O(1)**. If the original place is taken when you restore,
the item comes back as `name (2)` instead of overwriting anything. Code: [`src/recyclebin.c`](src/recyclebin.c).

### Safe names and no overwriting
Before any create or rename, the name is checked against Windows' rules: no `< > : " / \ | ? *`, not empty, not ending in a dot or space,
at most 255 characters, and not one of the device names Windows reserves (`CON`, `PRN`, `AUX`, `NUL`, `COM1`-`COM9`, `LPT1`-`LPT9`,
even with an extension like `con.txt`). The app explains which rule was broken.

When a copy, move, restore, compress or extract would land on an existing name, the app tries `name (2).ext`, `name (3).ext` and so on
until it finds a free one. Nothing is ever overwritten. A folder can also not be copied or moved into itself.
Code: `fm_validate_name` and `fm_unique_path` in [`src/util.c`](src/util.c).

### Auto-refresh
The app asks Windows to tell it when anything changes in the open folder (a **file monitor**). Changes often come in bursts
(a program saving a file triggers several events), so it waits until things are quiet for 0.4 seconds and then refreshes once.

### Instant filter box
The Filter box (Ctrl+E) hides rows of the current folder whose names do not contain what you type. It checks each name once,
O(n) for n items in the folder, which is instant for a single folder.

---

## Summary table

| Feature | Data structure / algorithm | Technique | Cost |
|---|---|---|---|
| Name **contains** search | Suffix array built with **SA-IS** | Induced sorting, recursion on a problem half the size, binary search | build O(n), search O(m log n + k) |
| Words **inside files** | **Two-Way** string matching + rare-byte skip | Critical factorization, periods | O(n + m), O(1) memory |
| Name **starts with** search | **Trie** (prefix tree) | Walk the typed letters | O(P + k) |
| **Exact** name search | **Hash table** | Hashing | O(1) average |
| **Compress / Extract** | **Huffman coding** with a **min-heap** | Greedy | O(n + k log k), k ≤ 256 |
| **Compare** two files | **LCS** with **Hirschberg's algorithm**, lines turned into numbers with a hash table | Dynamic programming + divide and conquer | O(n·m) time, O(n + m) memory |
| **Folder sizes** (Tree View) | **N-ary tree**, filled by **iterative DFS** with an explicit stack, totals added bottom-up | Post-order totals without recursion | O(n) |
| **50 largest files** | **Min-heap** of size 50 | Keep the best k | O(n log k) |
| **Space per file type** | **Hash table** extension → totals | Hashing | O(n) |
| Back / Forward | Two **stacks** | LIFO | O(1) |
| Undo (50 steps) | **Ring buffer** (bounded stack) | Circular indexing | O(1) |
| Recent folders | **LRU cache** (list + hash table) | | O(1) |
| Recycle Bin | **Hash table** id → entry, saved in `index.ini` | | O(1) per item |
| Copy / delete whole folders | **Iterative DFS** with an explicit stack | | O(n) |

Measured on a normal laptop:

| Test | Simple way | This app |
|---|---|---|
| Names containing "report" among 500,000 names | read every name: about 6 ms | suffix array finds the block in about 0.0002 ms (then time proportional to the matches) |
| A word in a 200 MB text file | simple loop: about 120 ms | about 20 ms (10 GB/s), as fast as the C library's tuned `strstr` |
| Worst case: "aaa...ab" in 20 MB of "a" | C library `strstr`: 2,174 ms | 1.4 ms |

Every algorithm is tested against a simple, obviously-correct version on thousands of random inputs (`make test`), so the fast
versions are known to give exactly the same answers.

<!-- docs -->
---

## Diagrams

Flowcharts and system analysis & design diagrams are in **[docs/DIAGRAMS.md](docs/DIAGRAMS.md)**:
system architecture, use case diagram, DFD level 0 and level 1, structure diagram, five flowcharts (program flow, paste, search,
Huffman compress/extract, Hirschberg compare), two sequence diagrams (delete + undo, search), a state diagram,
a data structures map and a picture of how the fast search works.

To see them as pictures, or export them as PDF, open **[docs/diagrams.html](docs/diagrams.html)** in Chrome or Edge.
It needs internet to draw the diagrams. Then press **Ctrl+P → Save as PDF**.
<!-- /docs -->

---

## Project structure

```
file-management-system/
├── Makefile                build, test, run, dist
├── setup.bat / run.bat     one-click setup and start
├── tools/copy-dlls.sh      used by make dist to collect the DLLs the app needs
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

`ds`, `fsops`, `recyclebin`, `scan`, `history`, `util`, `strsearch`, `huffman` and `textdiff` use only C and GLib (no GTK),
so the logic is tested without opening a window.

## Notes

- The Recycle Bin is the app's own. It lives in `%LOCALAPPDATA%\FileManagerC\RecycleBin`, so items deleted here
  are restored from the app, not from the Windows Recycle Bin.
- Settings (window size, last folder, hidden files on/off) are saved in `%LOCALAPPDATA%\FileManagerC\settings.ini`.
- Folders that Windows does not let your account read (some system folders) are skipped during search and tree view.
- Search and tree view stop after 1,000,000 items, so pointing them at a whole drive stays responsive.
  The app says when this happens.
