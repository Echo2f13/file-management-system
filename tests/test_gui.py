"""Drives the real main window offscreen. Dialog prompts are answered automatically."""

import os
import time

import pytest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QCoreApplication, QSettings  # noqa: E402
from PySide6.QtWidgets import QApplication, QMessageBox  # noqa: E402

from filemanager.core.fs_ops import FileOperations  # noqa: E402
from filemanager.core.recycle_bin import RecycleBin  # noqa: E402
from filemanager.ui import main_window as mw  # noqa: E402
from filemanager.ui.dialogs import PropertiesDialog, RecycleBinDialog, SearchDialog, TreeViewDialog  # noqa: E402


@pytest.fixture(scope="module")
def app():
    QCoreApplication.setOrganizationName("FileManagerTests")  # keep test settings away from the real app's
    QSettings.setDefaultFormat(QSettings.IniFormat)
    return QApplication.instance() or QApplication([])


@pytest.fixture
def window(app, tmp_path, monkeypatch):
    monkeypatch.setattr(QMessageBox, "question", lambda *a, **k: QMessageBox.Yes)
    monkeypatch.setattr(QMessageBox, "warning", lambda *a, **k: QMessageBox.Yes)
    monkeypatch.setattr(mw.QSettings, "value", lambda self, key, default=None, type=None: default)
    monkeypatch.setattr(mw.QSettings, "setValue", lambda self, key, value: None)
    root = tmp_path / "root"
    root.mkdir()
    ops = FileOperations(RecycleBin(str(tmp_path / "bin")))
    win = mw.MainWindow(ops, str(root))
    yield win
    win.task and win.task.wait()
    win.close()


def wait_for(win, timeout=10):
    deadline = time.time() + timeout
    while win.task and win.task.is_running() and time.time() < deadline:
        QApplication.processEvents()
        time.sleep(0.01)
    for _ in range(5):
        QApplication.processEvents()


def names(win):
    return [i.name for i in win.model.items()]


def answer_name(win, monkeypatch, name):
    monkeypatch.setattr(win, "_ask_name", lambda *a, **k: name)


def test_full_workflow(window, monkeypatch):
    win = window
    root = win.nav.current

    answer_name(win, monkeypatch, "docs")
    win.new_folder()
    answer_name(win, monkeypatch, "notes.txt")
    win.new_file()
    assert names(win) == ["docs", "notes.txt"]
    assert [i.name for i in win.selected_items()] == ["notes.txt"]

    answer_name(win, monkeypatch, "todo.txt")
    win.rename()
    assert names(win) == ["docs", "todo.txt"]

    # copy into the same folder makes a numbered copy
    win.copy()
    win.paste()
    wait_for(win)
    assert names(win) == ["docs", "todo (2).txt", "todo.txt"]

    # cut todo.txt into docs
    win._select_paths([os.path.join(root, "todo.txt")])
    win.cut()
    win.navigate(os.path.join(root, "docs"))
    win.paste()
    wait_for(win)
    assert names(win) == ["todo.txt"]

    win.go_back()
    assert win.nav.current == root
    win.go_forward()
    win.go_up()
    assert win.nav.current == root

    # delete to bin, then undo
    win._select_paths([os.path.join(root, "todo (2).txt")])
    win.delete()
    wait_for(win)
    assert names(win) == ["docs"]
    assert len(win.ops.bin) == 1
    win.undo()
    wait_for(win)
    assert names(win) == ["docs", "todo (2).txt"]
    assert len(win.ops.bin) == 0

    # permanent delete
    win._select_paths([os.path.join(root, "todo (2).txt")])
    win.delete_permanently()
    wait_for(win)
    assert names(win) == ["docs"]

    # quick filter
    win.filter_edit.setText("zzz")
    assert win.proxy.rowCount() == 0
    win.filter_edit.setText("")


def test_search_dialog_finds_files(window):
    root = window.nav.current
    os.makedirs(os.path.join(root, "a", "b"))
    for rel in ("a/report.txt", "a/b/report.pdf", "photo.png"):
        open(os.path.join(root, *rel.split("/")), "w").close()
    dialog = SearchDialog(root, window)
    dialog.name_edit.setText("report")
    dialog.search()
    deadline = time.time() + 10
    while dialog.task.is_running() and time.time() < deadline:
        QApplication.processEvents()
    QApplication.processEvents()
    assert dialog.results.rowCount() == 2
    dialog.ext_edit.setText("pdf")
    dialog.search()  # reuses the index, no rescan
    assert dialog.results.rowCount() == 1
    shown = []
    dialog.open_location.connect(shown.append)
    dialog._open_result(dialog.results.model().index(0, 0))
    assert shown and shown[0].endswith("report.pdf")
    dialog.close()


def test_tree_view_and_properties(window):
    root = window.nav.current
    os.makedirs(os.path.join(root, "sub"))
    with open(os.path.join(root, "sub", "big.bin"), "wb") as f:
        f.write(b"x" * 4096)
    dialog = TreeViewDialog(root, window)
    deadline = time.time() + 10
    while dialog.task.is_running() and time.time() < deadline:
        QApplication.processEvents()
    QApplication.processEvents()
    top = dialog.tree.topLevelItem(0)
    assert top is not None and "4.0 KB" in top.text(1)
    assert dialog.largest.item(0, 0).text() == "big.bin"
    dialog.close()

    props = PropertiesDialog(window.ops, os.path.join(root, "sub"), window)
    deadline = time.time() + 10
    while props.task.is_running() and time.time() < deadline:
        QApplication.processEvents()
    QApplication.processEvents()
    assert "1 files" in props.contains_label.text()
    props.reject()


def test_recycle_bin_dialog_restores(window):
    root = window.nav.current
    path = window.ops.create_file(root, "gone.txt")
    window.ops.delete([path])
    dialog = RecycleBinDialog(window.ops, window)
    assert dialog.table.rowCount() == 1
    dialog.table.selectRow(0)
    dialog.restore()
    assert os.path.exists(path)
    assert dialog.table.rowCount() == 0
    dialog.close()
