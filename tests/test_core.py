import os
import time

import pytest

from filemanager.core.datastructures import BoundedStack, DirNode, LRUCache, Stack, Trie
from filemanager.core.fs_ops import FileOperations, FileOpError
from filemanager.core.history import NavigationHistory
from filemanager.core.index import FileIndex, SearchCriteria, parse_extensions
from filemanager.core.recycle_bin import RecycleBin
from filemanager.core.utils import format_size, unique_path, validate_name


@pytest.fixture
def ops(tmp_path):
    return FileOperations(RecycleBin(str(tmp_path / "bin")))


@pytest.fixture
def work(tmp_path):
    folder = tmp_path / "work"
    folder.mkdir()
    return str(folder)


# ----- data structures -----------------------------------------------------

def test_stack_is_lifo():
    s = Stack()
    for i in range(3):
        s.push(i)
    assert [s.pop(), s.pop(), s.pop()] == [2, 1, 0]
    with pytest.raises(IndexError):
        s.pop()


def test_bounded_stack_drops_oldest():
    s = BoundedStack(2)
    for i in range(3):
        s.push(i)
    assert len(s) == 2
    assert [s.pop(), s.pop()] == [2, 1]


def test_trie_prefix_search_is_case_insensitive():
    t = Trie()
    t.insert("Report.txt", "a")
    t.insert("readme.md", "b")
    t.insert("photo.png", "c")
    assert sorted(t.starts_with("re")) == ["a", "b"]
    assert t.starts_with("REP") == ["a"]
    assert t.starts_with("x") == []


def test_dirnode_sizes_add_up():
    root = DirNode("root", "/r", True)
    sub = root.add_child(DirNode("sub", "/r/sub", True))
    root.add_child(DirNode("a", "/r/a", False, 10))
    sub.add_child(DirNode("b", "/r/sub/b", False, 5))
    assert root.compute_sizes() == 15
    assert sub.size == 5
    assert root.count() == (1, 2)


def test_lru_cache_evicts_least_recent():
    c = LRUCache(2)
    c.put("a")
    c.put("b")
    c.get("a")
    c.put("c")
    assert c.keys_recent_first() == ["c", "a"]


# ----- helpers -------------------------------------------------------------

def test_validate_name():
    assert validate_name("notes.txt") is None
    assert validate_name("") is not None
    assert validate_name("a:b") is not None
    assert validate_name("CON") is not None
    assert validate_name("con.txt") is not None
    assert validate_name("trailing.") is not None


def test_format_size():
    assert format_size(500) == "500 B"
    assert format_size(1536) == "1.5 KB"
    assert format_size(5 * 1024 ** 3) == "5.0 GB"


def test_unique_path(work):
    open(os.path.join(work, "a.txt"), "w").close()
    assert unique_path(work, "a.txt").endswith("a (2).txt")
    assert unique_path(work, "b.txt").endswith("b.txt")


# ----- file operations -----------------------------------------------------

def test_create_write_read(ops, work):
    path = ops.create_file(work, "note.txt", "hello")
    assert ops.read_text(path) == "hello"
    ops.write_text(path, "changed")
    assert ops.read_text(path) == "changed"
    with pytest.raises(FileOpError):
        ops.create_file(work, "note.txt")


def test_create_rejects_bad_names(ops, work):
    with pytest.raises(FileOpError):
        ops.create_folder(work, "bad/name")


def test_rename_and_undo(ops, work):
    path = ops.create_file(work, "a.txt")
    new = ops.rename(path, "b.txt")
    assert os.path.exists(new) and not os.path.exists(path)
    ops.undo()
    assert os.path.exists(path) and not os.path.exists(new)


def test_copy_into_same_folder_makes_numbered_copy(ops, work):
    path = ops.create_file(work, "a.txt", "x")
    created, errors = ops.copy([path], work)
    assert not errors
    assert os.path.basename(created[0]) == "a (2).txt"


def test_copy_folder_into_itself_is_refused(ops, work):
    folder = ops.create_folder(work, "f")
    created, errors = ops.copy([folder], folder)
    assert not created and errors


def test_move_and_undo(ops, work):
    src = ops.create_file(work, "a.txt")
    dest = ops.create_folder(work, "dest")
    moved, errors = ops.move([src], dest)
    assert not errors and os.path.exists(os.path.join(dest, "a.txt"))
    ops.undo()
    assert os.path.exists(src)


def test_delete_goes_to_bin_and_undo_restores(ops, work):
    folder = ops.create_folder(work, "f")
    ops.create_file(folder, "inner.txt", "data")
    entries, errors = ops.delete([folder])
    assert not errors and not os.path.exists(folder)
    assert len(ops.bin) == 1 and entries[0].size == 4
    ops.undo()
    assert os.path.exists(os.path.join(folder, "inner.txt"))
    assert len(ops.bin) == 0


def test_bin_restore_avoids_overwriting(ops, work):
    path = ops.create_file(work, "a.txt", "old")
    entries, _ = ops.delete([path])
    ops.create_file(work, "a.txt", "new")
    restored = ops.bin.restore(entries[0].id)
    assert os.path.basename(restored) == "a (2).txt"


def test_bin_survives_restart(tmp_path, work):
    bin_dir = str(tmp_path / "bin")
    ops = FileOperations(RecycleBin(bin_dir))
    path = ops.create_file(work, "a.txt")
    ops.delete([path])
    assert len(RecycleBin(bin_dir)) == 1
    RecycleBin(bin_dir).empty()
    assert len(RecycleBin(bin_dir)) == 0


def test_delete_permanently_handles_readonly(ops, work):
    path = ops.create_file(work, "ro.txt")
    ops.set_readonly(path, True)
    assert ops.get_info(path).readonly
    assert ops.delete_permanently([path]) == []
    assert not os.path.exists(path)


def test_undo_delete_after_items_left_the_bin(ops, work):
    a = ops.create_file(work, "a.txt")
    b = ops.create_file(work, "b.txt")
    entries, _ = ops.delete([a, b])
    ops.bin.restore(entries[0].id)  # restored by hand from the Recycle Bin window
    ops.undo()  # brings back only what is still in the bin
    assert os.path.exists(a) and os.path.exists(b)

    entries, _ = ops.delete([a])
    ops.bin.purge(entries[0].id)
    with pytest.raises(FileOpError, match="no longer in the Recycle Bin"):
        ops.undo()


def test_undo_with_nothing_to_undo(ops):
    with pytest.raises(FileOpError):
        ops.undo()


def test_list_dir_puts_folders_first(ops, work):
    ops.create_file(work, "a.txt")
    ops.create_folder(work, "z")
    assert [i.name for i in ops.list_dir(work)] == ["z", "a.txt"]


# ----- index and search ----------------------------------------------------

@pytest.fixture
def tree(work):
    os.makedirs(os.path.join(work, "docs", "old"))
    files = {"docs/report.txt": 100, "docs/old/report_2020.pdf": 5000, "photo.png": 2000, "readme.md": 10}
    for rel, size in files.items():
        with open(os.path.join(work, *rel.split("/")), "wb") as f:
            f.write(b"x" * size)
    return work


def test_index_sizes_and_counts(tree):
    index = FileIndex(tree).build()
    assert index.tree.size == 7110
    assert index.tree.count() == (2, 4)


def test_search_modes(tree):
    index = FileIndex(tree).build()
    names = lambda rs: sorted(r.name for r in rs)
    assert names(index.search(SearchCriteria(text="report"))) == ["report.txt", "report_2020.pdf"]
    assert names(index.search(SearchCriteria(text="re", mode="starts_with"))) == ["readme.md", "report.txt", "report_2020.pdf"]
    assert names(index.search(SearchCriteria(text="readme.md", mode="exact"))) == ["readme.md"]
    assert names(index.search(SearchCriteria(extensions=(".pdf", ".png")))) == ["photo.png", "report_2020.pdf"]
    assert names(index.search(SearchCriteria(min_size=1000, max_size=3000))) == ["photo.png"]
    assert names(index.search(SearchCriteria(include_files=False))) == ["docs", "old"]
    assert index.search(SearchCriteria(modified_after=time.time() + 3600)) == []


def test_largest_uses_heap(tree):
    index = FileIndex(tree).build()
    assert [r.name for r in index.largest(2)] == ["report_2020.pdf", "photo.png"]


def test_index_stops_at_limit(tree):
    index = FileIndex(tree).build(max_entries=2)
    assert index.truncated and len(index.records) == 2


def test_parse_extensions():
    assert parse_extensions("txt, .PDF  docx") == (".txt", ".pdf", ".docx")


# ----- navigation ----------------------------------------------------------

def test_navigation_back_and_forward(tmp_path):
    a, b, c = (str(tmp_path / n) for n in "abc")
    for p in (a, b, c):
        os.mkdir(p)
    nav = NavigationHistory(a)
    nav.visit(b)
    nav.visit(c)
    assert nav.back() == b and nav.back() == a and nav.back() is None
    assert nav.forward() == b
    nav.visit(c)
    assert not nav.can_go_forward()
    assert nav.recent_folders()[0] == c
