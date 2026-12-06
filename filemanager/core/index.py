"""Scans a folder once and builds the structures that search, tree view and size reports use.

tree        DirNode tree of everything under the root (tree view, folder sizes)
trie        Trie of file and folder names ("name starts with" search)
by_ext      dict: extension -> records (search by extension in O(1) per extension)
records     dict: path -> FileRecord (size and dates for filtering)
largest()   heapq.nlargest over the files, O(n log k) for the top k
"""

import heapq
import os
import stat
from dataclasses import dataclass

from .datastructures import DirNode, Trie

DEFAULT_MAX_ENTRIES = 500_000


@dataclass
class FileRecord:
    name: str
    path: str
    is_dir: bool
    size: int
    modified: float
    created: float

    @property
    def extension(self):
        return "" if self.is_dir else os.path.splitext(self.name)[1].lower()


@dataclass
class SearchCriteria:
    text: str = ""
    mode: str = "contains"  # "contains", "starts_with" or "exact"
    extensions: tuple = ()  # lower-case, with the dot: (".txt", ".pdf")
    include_folders: bool = True
    include_files: bool = True
    min_size: int = None  # bytes
    max_size: int = None
    modified_after: float = None  # timestamps
    modified_before: float = None


def parse_extensions(text):
    """'txt, .PDF  docx' -> ('.txt', '.pdf', '.docx')"""
    parts = text.replace(";", ",").replace(" ", ",").split(",")
    return tuple("." + p.strip().lstrip(".").lower() for p in parts if p.strip().lstrip("."))


def _is_link(entry):
    # Following symlinks or junctions (e.g. "Application Data") can loop forever, so skip them.
    if entry.is_symlink():
        return True
    is_junction = getattr(entry, "is_junction", None)
    return bool(is_junction and is_junction())


class FileIndex:
    def __init__(self, root):
        self.root_path = os.path.abspath(root)
        self.tree = DirNode(os.path.basename(self.root_path) or self.root_path, self.root_path, True)
        self.trie = Trie()
        self.by_ext = {}
        self.records = {}
        self.skipped_folders = 0  # folders we were not allowed to read
        self.truncated = False  # stopped early because max_entries was reached
        self.cancelled = False

    def build(self, max_entries=DEFAULT_MAX_ENTRIES, is_cancelled=None, progress=None):
        """Walk the folder tree with an explicit stack (iterative DFS).

        `is_cancelled()` is polled so the GUI can stop a long scan, and
        `progress(count, current_folder)` is called every 2000 entries.
        """
        stack = [self.tree]
        count = 0
        while stack:
            if is_cancelled and is_cancelled():
                self.cancelled = True
                break
            folder = stack.pop()
            try:
                with os.scandir(folder.path) as it:
                    entries = list(it)
            except OSError:
                self.skipped_folders += 1
                continue
            for entry in entries:
                try:
                    if _is_link(entry):
                        continue
                    st = entry.stat(follow_symlinks=False)
                except OSError:
                    continue
                is_dir = stat.S_ISDIR(st.st_mode)
                size = 0 if is_dir else st.st_size
                node = folder.add_child(DirNode(entry.name, entry.path, is_dir, size))
                record = FileRecord(
                    entry.name, entry.path, is_dir, size, st.st_mtime,
                    getattr(st, "st_birthtime", st.st_ctime),
                )
                self._add(record)
                if is_dir:
                    stack.append(node)
                count += 1
                if progress and count % 2000 == 0:
                    progress(count, folder.path)
                if count >= max_entries:
                    self.truncated = True
                    stack.clear()
                    break
        self.tree.compute_sizes()
        return self

    def _add(self, record):
        self.records[record.path] = record
        self.trie.insert(record.name, record.path)
        if not record.is_dir:
            self.by_ext.setdefault(record.extension, []).append(record)

    def search(self, criteria):
        """Records matching every criterion, sorted by name."""
        candidates = self._candidates(criteria)
        text = criteria.text.strip().lower()
        results = []
        for r in candidates:
            if r.is_dir and not criteria.include_folders:
                continue
            if not r.is_dir and not criteria.include_files:
                continue
            name = r.name.lower()
            if text:
                if criteria.mode == "exact" and name != text:
                    continue
                if criteria.mode == "contains" and text not in name:
                    continue
                if criteria.mode == "starts_with" and not name.startswith(text):
                    continue
            if criteria.extensions and r.extension not in criteria.extensions:
                continue
            if criteria.min_size is not None and (r.is_dir or r.size < criteria.min_size):
                continue
            if criteria.max_size is not None and (r.is_dir or r.size > criteria.max_size):
                continue
            if criteria.modified_after is not None and r.modified < criteria.modified_after:
                continue
            if criteria.modified_before is not None and r.modified > criteria.modified_before:
                continue
            results.append(r)
        results.sort(key=lambda r: (r.name.lower(), r.path.lower()))
        return results

    def _candidates(self, criteria):
        """Start from the smallest set an index can give us, then filter the rest linearly."""
        text = criteria.text.strip()
        if text and criteria.mode in ("starts_with", "exact"):
            return [self.records[p] for p in self.trie.starts_with(text)]
        if criteria.extensions:
            found = []
            for ext in criteria.extensions:
                found.extend(self.by_ext.get(ext, []))
            return found
        return self.records.values()

    def largest(self, k=50):
        """The k biggest files, using a heap instead of sorting everything."""
        files = (r for r in self.records.values() if not r.is_dir)
        return heapq.nlargest(k, files, key=lambda r: r.size)

    def extension_summary(self):
        """[(extension, file count, total bytes)], biggest total first."""
        rows = [(ext or "(no extension)", len(rs), sum(r.size for r in rs)) for ext, rs in self.by_ext.items()]
        rows.sort(key=lambda row: row[2], reverse=True)
        return rows
