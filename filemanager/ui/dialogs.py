"""Secondary windows: text editor, properties, search, folder tree/analysis and recycle bin."""

import os
import time

from PySide6.QtCore import QDate, QDateTime, QTime, Qt, Signal
from PySide6.QtGui import QFontDatabase, QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QAbstractItemView, QCheckBox, QComboBox, QDateEdit, QDialog, QDialogButtonBox, QDoubleSpinBox,
    QFileDialog, QFormLayout, QGridLayout, QHBoxLayout, QHeaderView, QLabel, QLineEdit, QMessageBox,
    QPlainTextEdit, QProgressBar, QPushButton, QStyle, QTableWidget, QTableWidgetItem, QTabWidget,
    QTreeWidget, QTreeWidgetItem, QVBoxLayout,
)

from ..core.fs_ops import FileOpError
from ..core.index import FileIndex, SearchCriteria, parse_extensions
from ..core.utils import file_type, format_size, format_time
from .workers import Task

NODE_ROLE = Qt.UserRole + 10
SIZE_UNITS = {"KB": 1024, "MB": 1024 ** 2, "GB": 1024 ** 3}


def _button(text, primary=False, danger=False, default=False):
    button = QPushButton(text)
    # Qt presses a dialog's "default" button when Enter is hit in any field. Only the
    # button marked default=True may react to Enter, never e.g. "Clear" or "Empty bin".
    button.setAutoDefault(False)
    button.setDefault(default)
    if primary:
        button.setProperty("primary", True)
    if danger:
        button.setProperty("danger", True)
    return button


def _label(text, heading=False, muted=False):
    label = QLabel(text)
    if heading:
        label.setProperty("heading", True)
    if muted:
        label.setProperty("muted", True)
    label.setWordWrap(True)
    return label


def _read_only_table(headers):
    table = QTableWidget(0, len(headers))
    table.setHorizontalHeaderLabels(headers)
    table.setEditTriggers(QAbstractItemView.NoEditTriggers)
    table.setSelectionBehavior(QAbstractItemView.SelectRows)
    table.verticalHeader().setVisible(False)
    table.setAlternatingRowColors(True)
    table.setShowGrid(False)
    # Long paths stay on one line and lose their middle: "C:\Users\...\Reports".
    table.setWordWrap(False)
    table.setTextElideMode(Qt.ElideMiddle)
    table.horizontalHeader().setStretchLastSection(True)
    return table


class SortableItem(QTableWidgetItem):
    """A table cell that shows text but sorts by a hidden value (bytes, timestamps)."""

    def __init__(self, text, sort_value):
        super().__init__(text)
        self._sort_value = sort_value

    def __lt__(self, other):
        if isinstance(other, SortableItem):
            return self._sort_value < other._sort_value
        return super().__lt__(other)


def _size_item(size):
    item = SortableItem(format_size(size), size)
    item.setTextAlignment(Qt.AlignRight | Qt.AlignVCenter)
    return item


# ----- text editor -----------------------------------------------------------

class EditorDialog(QDialog):
    """Opens a text file, lets the user change it and save it back."""

    def __init__(self, ops, path, parent=None):
        super().__init__(parent)
        self.ops = ops
        self.path = path
        self.resize(820, 600)
        self.setWindowFlag(Qt.WindowMaximizeButtonHint)

        self.editor = QPlainTextEdit()
        font = QFontDatabase.systemFont(QFontDatabase.FixedFont)
        font.setPointSize(10)
        self.editor.setFont(font)
        self.editor.setPlainText(ops.read_text(path))  # raises FileOpError for binary/huge files
        self.editor.document().setModified(False)
        self.editor.document().modificationChanged.connect(self._update_title)
        self.editor.textChanged.connect(self._update_counts)

        self.wrap = QCheckBox("Word wrap")
        self.wrap.setChecked(True)
        self.wrap.toggled.connect(
            lambda on: self.editor.setLineWrapMode(QPlainTextEdit.WidgetWidth if on else QPlainTextEdit.NoWrap)
        )
        self.counts = _label("", muted=True)
        save = _button("Save", primary=True)
        save.clicked.connect(self.save)
        close = _button("Close")
        close.clicked.connect(self.reject)
        QShortcut(QKeySequence.Save, self, activated=self.save)

        bottom = QHBoxLayout()
        bottom.addWidget(self.wrap)
        bottom.addWidget(self.counts, 1)
        bottom.addWidget(save)
        bottom.addWidget(close)
        layout = QVBoxLayout(self)
        layout.addWidget(_label(path, muted=True))
        layout.addWidget(self.editor, 1)
        layout.addLayout(bottom)
        self._update_title(False)
        self._update_counts()

    def _update_title(self, modified):
        self.setWindowTitle(("* " if modified else "") + os.path.basename(self.path) + " - Editor")

    def _update_counts(self):
        text = self.editor.toPlainText()
        self.counts.setText(f"{text.count(chr(10)) + 1 if text else 0} lines, {len(text)} characters")

    def save(self):
        try:
            self.ops.write_text(self.path, self.editor.toPlainText())
        except FileOpError as e:
            QMessageBox.warning(self, "Save failed", str(e))
            return False
        self.editor.document().setModified(False)
        return True

    def reject(self):
        # Esc, the Close button and the window's X all end up here, so unsaved text is never lost silently.
        if self.editor.document().isModified():
            answer = QMessageBox.question(
                self, "Unsaved changes", f"Save changes to '{os.path.basename(self.path)}'?",
                QMessageBox.Save | QMessageBox.Discard | QMessageBox.Cancel,
            )
            if answer == QMessageBox.Cancel or (answer == QMessageBox.Save and not self.save()):
                return
        super().reject()

    def closeEvent(self, event):
        event.ignore()
        self.reject()


# ----- properties ------------------------------------------------------------

def _scan_folder(task, path):
    """Total size, file count and folder count under `path`."""
    size = files = folders = 0
    for root, dirs, names in os.walk(path):
        if task.is_cancelled():
            return None
        folders += len(dirs)
        for name in names:
            try:
                size += os.path.getsize(os.path.join(root, name))
            except OSError:
                pass
            files += 1
        if files and files % 2000 == 0:
            task.report(files, root)
    return size, files, folders


class PropertiesDialog(QDialog):
    def __init__(self, ops, path, parent=None):
        super().__init__(parent)
        path = os.path.normpath(path)
        self.ops = ops
        self.path = path
        self.info = ops.get_info(path)
        self.task = None
        self.setWindowTitle(f"Properties - {self.info.name}")
        self.setMinimumWidth(460)

        form = QFormLayout()
        form.setLabelAlignment(Qt.AlignRight)
        form.addRow("Name:", QLabel(f"<b>{self.info.name}</b>"))
        form.addRow("Type:", QLabel(file_type(path, self.info.is_dir)))
        # A read-only field keeps long paths on one line (a wrapping label breaks them at odd places) and copies cleanly.
        location = QLineEdit(os.path.dirname(path) or path)
        location.setReadOnly(True)
        location.setCursorPosition(0)
        location.setMinimumWidth(380)
        form.addRow("Location:", location)
        self.size_label = QLabel(self._size_text(self.info.size) if not self.info.is_dir else "Calculating...")
        form.addRow("Size:", self.size_label)
        if self.info.is_dir:
            self.contains_label = QLabel("Calculating...")
            form.addRow("Contains:", self.contains_label)
        form.addRow("Created:", QLabel(format_time(self.info.created)))
        form.addRow("Modified:", QLabel(format_time(self.info.modified)))
        form.addRow("Accessed:", QLabel(format_time(self.info.accessed)))
        self.readonly = QCheckBox("Read-only (protect this item from changes)")
        self.readonly.setChecked(self.info.readonly)
        form.addRow("Attributes:", self.readonly)
        if self.info.hidden:
            form.addRow("", QLabel("Hidden"))

        buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        layout = QVBoxLayout(self)
        layout.addLayout(form)
        layout.addWidget(buttons)

        if self.info.is_dir:
            self.task = Task(lambda t: _scan_folder(t, path), self)
            self.task.progress.connect(lambda n, _: self.contains_label.setText(f"{n:,} files so far..."))
            self.task.finished.connect(self._show_folder_totals)
            self.task.failed.connect(lambda msg: self.size_label.setText(f"Could not calculate: {msg}"))
            self.task.start()

    @staticmethod
    def _size_text(size):
        return f"{format_size(size)} ({size:,} bytes)"

    def _show_folder_totals(self, result):
        if result is None:
            return
        size, files, folders = result
        self.size_label.setText(self._size_text(size))
        self.contains_label.setText(f"{files:,} files, {folders:,} folders")

    def accept(self):
        if self.readonly.isChecked() != self.info.readonly:
            try:
                self.ops.set_readonly(self.path, self.readonly.isChecked())
            except FileOpError as e:
                QMessageBox.warning(self, "Could not change attribute", str(e))
                return
        super().accept()

    def done(self, result):
        if self.task and self.task.is_running():
            self.task.cancel()
            self.task.wait()
        super().done(result)


# ----- search ----------------------------------------------------------------

class SearchDialog(QDialog):
    """Search a folder and everything below it by name, extension, size and date.

    The folder is scanned once into a FileIndex; later searches in the same
    folder reuse it until the files change or the user presses Rescan.
    """

    open_location = Signal(str)  # path of a result to show in the main window

    def __init__(self, root, parent=None):
        super().__init__(parent)
        self.setWindowTitle("Search Files and Folders")
        self.resize(900, 640)
        self.setWindowFlag(Qt.WindowMaximizeButtonHint)
        self.index = None
        self.task = None

        self.root_edit = QLineEdit(os.path.normpath(root))
        browse = _button("Browse...")
        browse.clicked.connect(self._browse)
        self.name_edit = QLineEdit()
        self.name_edit.setPlaceholderText("Part of the name, e.g. report")
        self.mode = QComboBox()
        self.mode.addItems(["Contains", "Starts with", "Exact name"])
        self.ext_edit = QLineEdit()
        self.ext_edit.setPlaceholderText("e.g. txt, pdf, docx (empty = any)")
        self.kind = QComboBox()
        self.kind.addItems(["Files and folders", "Files only", "Folders only"])

        self.min_on, self.min_size, self.min_unit = self._size_row()
        self.max_on, self.max_size, self.max_unit = self._size_row()
        self.after_on, self.after_date = self._date_row(QDate.currentDate().addMonths(-1))
        self.before_on, self.before_date = self._date_row(QDate.currentDate())

        grid = QGridLayout()
        grid.addWidget(QLabel("Look in:"), 0, 0)
        grid.addWidget(self.root_edit, 0, 1, 1, 3)
        grid.addWidget(browse, 0, 4)
        grid.addWidget(QLabel("Name:"), 1, 0)
        grid.addWidget(self.name_edit, 1, 1, 1, 2)
        grid.addWidget(self.mode, 1, 3, 1, 2)
        grid.addWidget(QLabel("Extensions:"), 2, 0)
        grid.addWidget(self.ext_edit, 2, 1, 1, 2)
        grid.addWidget(self.kind, 2, 3, 1, 2)
        grid.addWidget(self.min_on, 3, 0)
        grid.addLayout(self._pair(self.min_size, self.min_unit), 3, 1)
        grid.addWidget(self.max_on, 3, 2)
        grid.addLayout(self._pair(self.max_size, self.max_unit), 3, 3, 1, 2)
        grid.addWidget(self.after_on, 4, 0)
        grid.addWidget(self.after_date, 4, 1)
        grid.addWidget(self.before_on, 4, 2)
        grid.addWidget(self.before_date, 4, 3, 1, 2)
        self.min_on.setText("Min size:")
        self.max_on.setText("Max size:")
        self.after_on.setText("Modified after:")
        self.before_on.setText("Modified before:")
        grid.setColumnStretch(1, 1)
        grid.setColumnStretch(3, 1)

        # Enter in any filter field presses Search.
        self.search_button = _button("Search", primary=True, default=True)
        self.search_button.clicked.connect(lambda: self.search())
        self.rescan_button = _button("Rescan folder")
        self.rescan_button.setToolTip("Scan the folder again to pick up changes")
        self.rescan_button.clicked.connect(lambda: self.search(force_rescan=True))
        self.cancel_button = _button("Stop")
        self.cancel_button.setEnabled(False)
        self.cancel_button.clicked.connect(lambda: self.task and self.task.cancel())
        clear = _button("Clear filters")
        clear.clicked.connect(self._clear)
        buttons = QHBoxLayout()
        buttons.addWidget(clear)
        buttons.addStretch(1)
        buttons.addWidget(self.cancel_button)
        buttons.addWidget(self.rescan_button)
        buttons.addWidget(self.search_button)

        self.progress = QProgressBar()
        self.progress.setRange(0, 0)
        self.progress.setVisible(False)
        self.progress.setMaximumHeight(6)
        self.progress.setTextVisible(False)
        self.status = _label("Fill in any of the filters and press Search.", muted=True)

        self.results = _read_only_table(["Name", "Folder", "Size", "Date modified"])
        self.results.setSortingEnabled(True)
        self.results.horizontalHeader().setSectionResizeMode(0, QHeaderView.Interactive)
        self.results.setColumnWidth(0, 240)
        self.results.setColumnWidth(1, 360)
        self.results.setColumnWidth(2, 90)
        self.results.doubleClicked.connect(self._open_result)
        self.results.setToolTip("Double-click a result to show it in the main window")

        layout = QVBoxLayout(self)
        layout.addLayout(grid)
        layout.addLayout(buttons)
        layout.addWidget(self.progress)
        layout.addWidget(self.status)
        layout.addWidget(self.results, 1)
        self.name_edit.setFocus()

    def _size_row(self):
        on = QCheckBox()
        size = QDoubleSpinBox()
        size.setRange(0, 1024 * 1024)
        size.setDecimals(1)
        size.setValue(1)
        unit = QComboBox()
        unit.addItems(list(SIZE_UNITS))
        unit.setCurrentText("MB")
        for widget in (size, unit):
            widget.setEnabled(False)
            on.toggled.connect(widget.setEnabled)
        return on, size, unit

    def _date_row(self, initial):
        on = QCheckBox()
        date = QDateEdit(initial)
        date.setCalendarPopup(True)
        date.setDisplayFormat("dd-MM-yyyy")
        date.setEnabled(False)
        on.toggled.connect(date.setEnabled)
        return on, date

    @staticmethod
    def _pair(a, b):
        row = QHBoxLayout()
        row.addWidget(a, 1)
        row.addWidget(b)
        return row

    def _browse(self):
        folder = QFileDialog.getExistingDirectory(self, "Search in folder", self.root_edit.text())
        if folder:
            self.root_edit.setText(os.path.normpath(folder))

    def _clear(self):
        self.name_edit.clear()
        self.ext_edit.clear()
        self.mode.setCurrentIndex(0)
        self.kind.setCurrentIndex(0)
        for box in (self.min_on, self.max_on, self.after_on, self.before_on):
            box.setChecked(False)

    def invalidate(self):
        """Called by the main window whenever files change, so the next search rescans."""
        self.index = None

    def _criteria(self):
        criteria = SearchCriteria(
            text=self.name_edit.text(),
            mode=("contains", "starts_with", "exact")[self.mode.currentIndex()],
            extensions=parse_extensions(self.ext_edit.text()),
            include_files=self.kind.currentIndex() != 2,
            include_folders=self.kind.currentIndex() != 1,
        )
        if self.min_on.isChecked():
            criteria.min_size = int(self.min_size.value() * SIZE_UNITS[self.min_unit.currentText()])
        if self.max_on.isChecked():
            criteria.max_size = int(self.max_size.value() * SIZE_UNITS[self.max_unit.currentText()])
        if self.after_on.isChecked():
            criteria.modified_after = QDateTime(self.after_date.date(), QTime(0, 0)).toSecsSinceEpoch()
        if self.before_on.isChecked():
            criteria.modified_before = QDateTime(self.before_date.date(), QTime(23, 59, 59)).toSecsSinceEpoch()
        return criteria

    def search(self, force_rescan=False):
        if self.task and self.task.is_running():
            return
        root = os.path.normpath(self.root_edit.text().strip())
        if not os.path.isdir(root):
            QMessageBox.warning(self, "Search", "Please choose a folder that exists.")
            return
        criteria = self._criteria()
        if self.index and self.index.root_path == os.path.abspath(root) and not force_rescan:
            self._show_results(self.index, criteria)
            return

        def scan(task):
            return FileIndex(root).build(
                is_cancelled=task.is_cancelled,
                progress=lambda n, folder: task.report(n, folder),
            )

        self.task = Task(scan, self)
        self.task.progress.connect(lambda n, folder: self.status.setText(f"Scanning... {n:,} items ({folder})"))
        self.task.finished.connect(lambda index: self._scan_done(index, criteria))
        self.task.failed.connect(self._scan_failed)
        self._set_busy(True)
        self.status.setText("Scanning folder...")
        self.task.start()

    def _scan_done(self, index, criteria):
        self._set_busy(False)
        if index.cancelled:
            self.status.setText("Search stopped.")
            return
        self.index = index
        self._show_results(index, criteria)

    def _scan_failed(self, message):
        self._set_busy(False)
        self.status.setText(f"Search failed: {message}")

    def _set_busy(self, busy):
        self.progress.setVisible(busy)
        self.search_button.setEnabled(not busy)
        self.rescan_button.setEnabled(not busy)
        self.cancel_button.setEnabled(busy)

    def _show_results(self, index, criteria):
        started = time.perf_counter()
        results = index.search(criteria)
        elapsed = (time.perf_counter() - started) * 1000

        self.results.setSortingEnabled(False)
        self.results.setRowCount(len(results))
        for row, record in enumerate(results):
            name = QTableWidgetItem(record.name)
            name.setData(Qt.UserRole, record.path)
            if record.is_dir:
                name.setText(record.name + "  (folder)")
            self.results.setItem(row, 0, name)
            self.results.setItem(row, 1, QTableWidgetItem(os.path.dirname(record.path)))
            self.results.setItem(row, 2, _size_item(record.size) if not record.is_dir else SortableItem("", -1))
            self.results.setItem(row, 3, SortableItem(format_time(record.modified), record.modified))
        self.results.setSortingEnabled(True)

        notes = []
        if index.skipped_folders:
            notes.append(f"{index.skipped_folders} folder(s) could not be read")
        if index.truncated:
            notes.append("folder too large, only part of it was scanned")
        self.status.setText(
            f"{len(results):,} result(s) in {elapsed:.0f} ms, searched {len(index.records):,} items"
            + (f" ({'; '.join(notes)})" if notes else "")
        )

    def _open_result(self, index):
        path = self.results.item(index.row(), 0).data(Qt.UserRole)
        if os.path.exists(path):
            self.open_location.emit(path)
        else:
            QMessageBox.information(self, "Search", "That item no longer exists. Press Rescan folder.")

    def done(self, result):
        if self.task and self.task.is_running():
            self.task.cancel()
            self.task.wait()
        super().done(result)


# ----- tree view and folder analysis -----------------------------------------

class TreeViewDialog(QDialog):
    """Shows every folder and file under a folder as a tree with sizes,
    plus the largest files and a size breakdown by file type."""

    open_location = Signal(str)

    def __init__(self, root, parent=None):
        super().__init__(parent)
        root = os.path.normpath(root)
        self.root = root
        self.setWindowTitle(f"Tree View - {root}")
        self.resize(860, 640)
        self.setWindowFlag(Qt.WindowMaximizeButtonHint)

        self.summary = _label("Scanning folder...", heading=True)
        self.progress = QProgressBar()
        self.progress.setRange(0, 0)
        self.progress.setMaximumHeight(6)
        self.progress.setTextVisible(False)

        self.tree = QTreeWidget()
        self.tree.setHeaderLabels(["Name", "Size", "% of parent", "Items"])
        self.tree.setColumnWidth(0, 380)
        self.tree.setColumnWidth(1, 100)
        self.tree.setAlternatingRowColors(True)
        self.tree.itemExpanded.connect(self._fill_children)
        self.tree.itemDoubleClicked.connect(self._open_tree_item)

        self.largest = _read_only_table(["Name", "Size", "Folder"])
        self.largest.setColumnWidth(0, 260)
        self.largest.setColumnWidth(1, 100)
        self.largest.doubleClicked.connect(
            lambda i: self.open_location.emit(self.largest.item(i.row(), 0).data(Qt.UserRole))
        )
        self.types = _read_only_table(["Type", "Files", "Total size"])
        self.types.setColumnWidth(0, 200)

        tabs = QTabWidget()
        tabs.addTab(self.tree, "Folder tree")
        tabs.addTab(self.largest, "Largest files")
        tabs.addTab(self.types, "Space by file type")

        refresh = _button("Rescan")
        refresh.clicked.connect(self.scan)
        close = _button("Close")
        close.clicked.connect(self.close)
        bottom = QHBoxLayout()
        bottom.addWidget(_label("Double-click an item to show it in the main window. "
                                "Folders load their contents when you expand them.", muted=True), 1)
        bottom.addWidget(refresh)
        bottom.addWidget(close)

        layout = QVBoxLayout(self)
        layout.addWidget(self.summary)
        layout.addWidget(self.progress)
        layout.addWidget(tabs, 1)
        layout.addLayout(bottom)
        self.task = None
        self.scan()

    def scan(self):
        if self.task and self.task.is_running():
            return
        self.tree.clear()
        self.progress.setVisible(True)
        self.summary.setText("Scanning folder...")
        root = self.root
        self.task = Task(
            lambda t: FileIndex(root).build(is_cancelled=t.is_cancelled, progress=lambda n, f: t.report(n, f)),
            self,
        )
        self.task.progress.connect(lambda n, _: self.summary.setText(f"Scanning folder... {n:,} items"))
        self.task.finished.connect(self._show)
        self.task.failed.connect(lambda msg: self.summary.setText(f"Scan failed: {msg}"))
        self.task.start()

    def _show(self, index):
        self.progress.setVisible(False)
        if index.cancelled:
            return
        root = index.tree
        folders, files = root.count()
        note = ""
        if index.skipped_folders:
            note += f"  ·  {index.skipped_folders} folder(s) not readable"
        if index.truncated:
            note += "  ·  very large folder, partly scanned"
        self.summary.setText(f"{root.path}   —   {format_size(root.size)}  ·  {folders:,} folders  ·  {files:,} files{note}")

        top = self._make_item(root, root.size)
        self.tree.addTopLevelItem(top)
        top.setExpanded(True)

        biggest = index.largest(100)
        self.largest.setRowCount(len(biggest))
        for row, record in enumerate(biggest):
            name = QTableWidgetItem(record.name)
            name.setData(Qt.UserRole, record.path)
            self.largest.setItem(row, 0, name)
            self.largest.setItem(row, 1, _size_item(record.size))
            self.largest.setItem(row, 2, QTableWidgetItem(os.path.dirname(record.path)))

        summary = index.extension_summary()
        self.types.setRowCount(len(summary))
        for row, (ext, count, size) in enumerate(summary):
            self.types.setItem(row, 0, QTableWidgetItem(ext))
            count_item = SortableItem(f"{count:,}", count)
            count_item.setTextAlignment(Qt.AlignRight | Qt.AlignVCenter)
            self.types.setItem(row, 1, count_item)
            self.types.setItem(row, 2, _size_item(size))

    def _make_item(self, node, parent_size):
        item = QTreeWidgetItem([node.name, format_size(node.size)])
        share = (node.size / parent_size * 100) if parent_size else 0
        item.setText(2, f"{share:.1f} %")
        if node.is_dir:
            folders, files = len([c for c in node.children if c.is_dir]), len([c for c in node.children if not c.is_dir])
            item.setText(3, f"{folders} folders, {files} files")
            if node.children:
                # A placeholder child so the expand arrow shows; real children load on expand.
                item.addChild(QTreeWidgetItem(["..."]))
        item.setTextAlignment(1, Qt.AlignRight | Qt.AlignVCenter)
        item.setTextAlignment(2, Qt.AlignRight | Qt.AlignVCenter)
        item.setData(0, NODE_ROLE, node)
        item.setIcon(0, self.style().standardIcon(QStyle.SP_DirIcon if node.is_dir else QStyle.SP_FileIcon))
        return item

    def _fill_children(self, item):
        node = item.data(0, NODE_ROLE)
        if node is None or item.data(1, NODE_ROLE):
            return
        item.setData(1, NODE_ROLE, True)  # mark as loaded
        item.takeChildren()
        children = sorted(node.children, key=lambda n: (not n.is_dir, -n.size, n.name.lower()))
        item.addChildren([self._make_item(child, node.size) for child in children])

    def _open_tree_item(self, item, _column):
        node = item.data(0, NODE_ROLE)
        if node is not None:
            self.open_location.emit(node.path)

    def done(self, result):
        if self.task and self.task.is_running():
            self.task.cancel()
            self.task.wait()
        super().done(result)


# ----- recycle bin -----------------------------------------------------------

class RecycleBinDialog(QDialog):
    changed = Signal()  # items were restored or removed

    def __init__(self, ops, parent=None):
        super().__init__(parent)
        self.ops = ops
        self.setWindowTitle("Recycle Bin")
        self.resize(820, 480)

        self.table = _read_only_table(["Name", "Original location", "Date deleted", "Size"])
        self.table.setSelectionMode(QAbstractItemView.ExtendedSelection)
        self.table.setSortingEnabled(True)
        self.table.setColumnWidth(0, 200)
        self.table.setColumnWidth(1, 330)
        self.table.setColumnWidth(2, 130)
        self.table.itemSelectionChanged.connect(self._update_buttons)
        self.table.doubleClicked.connect(lambda _: self.restore())

        self.restore_button = _button("Restore", primary=True)
        self.restore_button.clicked.connect(self.restore)
        self.purge_button = _button("Delete permanently", danger=True)
        self.purge_button.clicked.connect(self.purge)
        self.empty_button = _button("Empty Recycle Bin", danger=True)
        self.empty_button.clicked.connect(self.empty)
        close = _button("Close", default=True)
        close.clicked.connect(self.close)
        self.summary = _label("", muted=True)

        buttons = QHBoxLayout()
        buttons.addWidget(self.summary, 1)
        buttons.addWidget(self.empty_button)
        buttons.addWidget(self.purge_button)
        buttons.addWidget(self.restore_button)
        buttons.addWidget(close)
        layout = QVBoxLayout(self)
        layout.addWidget(_label("Items deleted in File Manager are kept here until you empty the bin.", muted=True))
        layout.addWidget(self.table, 1)
        layout.addLayout(buttons)
        self.reload()

    def reload(self):
        entries = self.ops.bin.entries()
        self.table.setSortingEnabled(False)
        self.table.setRowCount(len(entries))
        for row, entry in enumerate(entries):
            name = QTableWidgetItem(entry.name + ("  (folder)" if entry.is_dir else ""))
            name.setData(Qt.UserRole, entry.id)
            self.table.setItem(row, 0, name)
            self.table.setItem(row, 1, QTableWidgetItem(os.path.dirname(entry.original_path)))
            self.table.setItem(row, 2, SortableItem(format_time(entry.deleted_at), entry.deleted_at))
            self.table.setItem(row, 3, _size_item(entry.size))
        self.table.setSortingEnabled(True)
        # Never leave a row selected that the user did not pick, or the next click could purge it.
        self.table.clearSelection()
        self.table.setCurrentItem(None)
        self.summary.setText(f"{len(entries)} item(s), {format_size(self.ops.bin.total_size())}")
        self._update_buttons()

    def _selected_ids(self):
        rows = {i.row() for i in self.table.selectedIndexes()}
        return [self.table.item(r, 0).data(Qt.UserRole) for r in sorted(rows)]

    def _update_buttons(self):
        has_selection = bool(self._selected_ids())
        self.restore_button.setEnabled(has_selection)
        self.purge_button.setEnabled(has_selection)
        self.empty_button.setEnabled(len(self.ops.bin) > 0)

    def restore(self):
        ids = self._selected_ids()
        errors = []
        for entry_id in ids:
            try:
                self.ops.bin.restore(entry_id)
            except (OSError, KeyError) as e:
                errors.append(str(e))
        self._after_change(errors)

    def purge(self):
        ids = self._selected_ids()
        if not ids:
            return
        names = [e.name for e in self.ops.bin.entries() if e.id in ids]
        what = f"'{names[0]}'" if len(names) == 1 else f"these {len(names)} items"
        answer = QMessageBox.warning(
            self, "Delete permanently",
            f"Permanently delete {what}?\nThis cannot be undone.",
            QMessageBox.Yes | QMessageBox.No, QMessageBox.No,
        )
        if answer != QMessageBox.Yes:
            return
        for entry_id in ids:
            self.ops.bin.purge(entry_id)
        self._after_change([])

    def empty(self):
        answer = QMessageBox.warning(
            self, "Empty Recycle Bin",
            f"Permanently delete all {len(self.ops.bin)} item(s) in the Recycle Bin?\nThis cannot be undone.",
            QMessageBox.Yes | QMessageBox.No, QMessageBox.No,
        )
        if answer == QMessageBox.Yes:
            self.ops.bin.empty()
            self._after_change([])

    def _after_change(self, errors):
        self.reload()
        self.changed.emit()
        if errors:
            QMessageBox.warning(self, "Recycle Bin", "\n".join(errors))


# ----- keyboard shortcuts ----------------------------------------------------

SHORTCUTS = [
    ("Open selected item", "Enter / double-click"),
    ("New file", "Ctrl+N"),
    ("New folder", "Ctrl+Shift+N"),
    ("Rename", "F2"),
    ("Copy / Cut / Paste", "Ctrl+C / Ctrl+X / Ctrl+V"),
    ("Delete (to Recycle Bin)", "Delete"),
    ("Delete permanently", "Shift+Delete"),
    ("Undo last action", "Ctrl+Z"),
    ("Select all", "Ctrl+A"),
    ("Search", "Ctrl+F"),
    ("Filter current folder", "Ctrl+E"),
    ("Go to address bar", "Ctrl+L"),
    ("Back / Forward", "Alt+Left / Alt+Right"),
    ("Up one folder", "Backspace / Alt+Up"),
    ("Refresh", "F5"),
    ("Tree view (folder sizes)", "Ctrl+T"),
    ("Recycle Bin", "Ctrl+B"),
    ("This list of shortcuts", "F1"),
    ("Properties", "Alt+Enter"),
    ("Show hidden files", "Ctrl+H"),
]


def show_shortcuts(parent):
    rows = "".join(f"<tr><td style='padding:3px 18px 3px 0'>{a}</td><td><b>{k}</b></td></tr>" for a, k in SHORTCUTS)
    box = QMessageBox(parent)
    box.setWindowTitle("Keyboard shortcuts")
    box.setTextFormat(Qt.RichText)
    box.setText(f"<table>{rows}</table>")
    box.exec()
