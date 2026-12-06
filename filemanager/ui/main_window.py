"""The main window: folder tree on the left, file list on the right, toolbar and menus on top."""

import os
import string
import subprocess

from PySide6.QtCore import QDir, QFileSystemWatcher, QItemSelectionModel, QSettings, QSize, Qt, QTimer, QUrl
from PySide6.QtGui import QAction, QDesktopServices, QIcon, QKeySequence, QPainter, QPixmap
from PySide6.QtWidgets import (
    QAbstractItemView, QApplication, QFileSystemModel, QHBoxLayout, QHeaderView, QInputDialog, QLabel,
    QLineEdit, QListWidget, QListWidgetItem, QMainWindow, QMenu, QMessageBox, QProgressBar, QSplitter,
    QStyle, QTableView, QToolBar, QTreeView, QVBoxLayout, QWidget,
)

from .. import APP_NAME, APP_VERSION
from ..core.fs_ops import FileOpError
from ..core.history import NavigationHistory
from ..core.utils import format_size, unique_path
from .dialogs import (
    EditorDialog, PropertiesDialog, RecycleBinDialog, SearchDialog, TreeViewDialog, show_shortcuts,
)
from .file_model import INFO_ROLE, NAME, FileSortProxy, FileTableModel, IconCache
from .workers import Task

# Opened in the built-in editor on double-click; everything else opens in its Windows default app.
TEXT_EXTENSIONS = {
    ".txt", ".md", ".log", ".csv", ".json", ".xml", ".yaml", ".yml", ".ini", ".cfg", ".conf", ".py",
    ".c", ".h", ".cpp", ".java", ".js", ".ts", ".html", ".css", ".sql", ".bat", ".ps1", ".sh", ".toml",
}


def _known_folder(name):
    path = os.path.join(os.path.expanduser("~"), name)
    return path if os.path.isdir(path) else None


def _with_faded_disabled(icon, size=18):
    """Fusion's disabled arrows look the same as enabled ones; draw a clearly faded copy."""
    normal = icon.pixmap(size, size)
    faded = QPixmap(normal.size())
    faded.setDevicePixelRatio(normal.devicePixelRatio())
    faded.fill(Qt.transparent)
    painter = QPainter(faded)
    painter.setOpacity(0.3)
    painter.drawPixmap(0, 0, normal)
    painter.end()
    result = QIcon(icon)
    result.addPixmap(faded, QIcon.Disabled)
    return result


def _drives():
    return [f"{letter}:\\" for letter in string.ascii_uppercase if os.path.exists(f"{letter}:\\")]


class MainWindow(QMainWindow):
    def __init__(self, ops, start_path=None):
        super().__init__()
        self.ops = ops
        self.settings = QSettings("FileManager", "FileManager")
        self.show_hidden = self.settings.value("show_hidden", False, type=bool)
        self.clipboard = []  # paths copied or cut inside the app
        self.clipboard_cut = False
        self.task = None
        self.search_dialog = None
        self.tree_dialogs = []  # open Tree View windows, closed together with the main window
        self.icons = IconCache()

        start = start_path or self.settings.value("last_folder", "") or os.path.expanduser("~")
        if not os.path.isdir(start):
            start = os.path.expanduser("~")
        self.nav = NavigationHistory(os.path.normpath(start))
        self._shown_path = None  # the folder whose listing is in the model

        self.setWindowTitle(APP_NAME)
        self.resize(1200, 740)
        self._build_actions()
        self._build_ui()
        self._build_menus()

        # Refresh automatically when something else changes the open folder.
        self.watcher = QFileSystemWatcher(self)
        self.watcher.directoryChanged.connect(lambda _: self.refresh_timer.start())
        self.refresh_timer = QTimer(self, singleShot=True, interval=400)
        self.refresh_timer.timeout.connect(self.refresh)

        geometry = self.settings.value("geometry")
        if geometry is not None:
            self.restoreGeometry(geometry)
        self.navigate(self.nav.current, record=False)

    # ----- building the window -----------------------------------------------

    def _action(self, text, slot, shortcut=None, icon=None, tip=None):
        action = QAction(text, self)
        action.triggered.connect(slot)
        if shortcut:
            if isinstance(shortcut, (list, tuple)):
                action.setShortcuts([QKeySequence(s) for s in shortcut])
            else:
                action.setShortcut(QKeySequence(shortcut))
        if icon is not None:
            action.setIcon(_with_faded_disabled(self.style().standardIcon(icon)))
        if tip or shortcut:
            keys = action.shortcut().toString()
            action.setToolTip(f"{tip or text}" + (f" ({keys})" if keys else ""))
        self.addAction(action)
        return action

    def _build_actions(self):
        S = QStyle.StandardPixmap
        self.back_action = self._action("Back", self.go_back, ["Alt+Left"], S.SP_ArrowBack)
        self.forward_action = self._action("Forward", self.go_forward, ["Alt+Right"], S.SP_ArrowForward)
        self.up_action = self._action("Up", self.go_up, ["Alt+Up"], S.SP_ArrowUp, "Up one folder")
        self.refresh_action = self._action("Refresh", self.refresh, "F5", S.SP_BrowserReload)
        self.new_file_action = self._action("New File", self.new_file, "Ctrl+N", S.SP_FileIcon)
        self.new_folder_action = self._action("New Folder", self.new_folder, "Ctrl+Shift+N", S.SP_FileDialogNewFolder)
        self.open_action = self._action("Open", self.open_selected, None, S.SP_DialogOpenButton)
        self.edit_action = self._action("Edit as Text", self.edit_selected, None, S.SP_FileDialogContentsView)
        self.open_default_action = self._action("Open with Default App", self.open_with_default_app)
        self.show_in_explorer_action = self._action("Show in Windows Explorer", self.show_in_explorer)
        self.cut_action = self._action("Cut", self.cut, "Ctrl+X")
        self.copy_action = self._action("Copy", self.copy, "Ctrl+C")
        self.paste_action = self._action("Paste", self.paste, "Ctrl+V", S.SP_DialogApplyButton)
        self.rename_action = self._action("Rename", self.rename, "F2", S.SP_FileDialogDetailedView)
        self.delete_action = self._action("Delete", self.delete, "Delete", S.SP_TrashIcon, "Move to Recycle Bin")
        self.delete_perm_action = self._action("Delete Permanently", self.delete_permanently, "Shift+Delete")
        self.undo_action = self._action("Undo", self.undo, "Ctrl+Z", S.SP_ArrowLeft)
        self.select_all_action = self._action("Select All", self.select_all, "Ctrl+A")
        self.properties_action = self._action("Properties", self.properties, "Alt+Return", S.SP_FileDialogInfoView)
        self.search_action = self._action("Search", self.open_search, "Ctrl+F", S.SP_FileDialogContentsView,
                                          "Search this folder and its sub-folders")
        self.tree_action = self._action("Tree View", self.open_tree_view, "Ctrl+T", S.SP_DirLinkIcon,
                                        "Folder tree of this folder with sizes, largest files, space by type")
        self.tree_selected_action = self._action("Tree View of This Folder", self.open_tree_view_selected,
                                                 None, S.SP_DirLinkIcon)
        self.bin_action = self._action("Recycle Bin", self.open_recycle_bin, "Ctrl+B", S.SP_TrashIcon)
        self.hidden_action = self._action("Show Hidden Files", self.toggle_hidden, "Ctrl+H")
        self.hidden_action.setCheckable(True)
        self.hidden_action.setChecked(self.show_hidden)
        self.address_focus_action = self._action("Go to Address Bar", self._focus_address, "Ctrl+L")
        self.filter_focus_action = self._action("Filter", lambda: self.filter_edit.setFocus(), "Ctrl+E")
        self.shortcuts_action = self._action("Keyboard Shortcuts", lambda: show_shortcuts(self), "F1")
        self.about_action = self._action("About", self.about)
        self.exit_action = self._action("Exit", self.close, "Ctrl+Q")

    def _build_ui(self):
        toolbar = QToolBar("Main")
        toolbar.setMovable(False)
        toolbar.setIconSize(QSize(18, 18))
        toolbar.setToolButtonStyle(Qt.ToolButtonTextBesideIcon)
        for action in (self.back_action, self.forward_action, self.up_action, self.refresh_action):
            toolbar.addAction(action)
        for widget_action in (self.back_action, self.forward_action, self.up_action, self.refresh_action):
            toolbar.widgetForAction(widget_action).setToolButtonStyle(Qt.ToolButtonIconOnly)
        toolbar.addSeparator()
        for action in (self.new_file_action, self.new_folder_action):
            toolbar.addAction(action)
        toolbar.addSeparator()
        for action in (self.copy_action, self.cut_action, self.paste_action, self.rename_action,
                       self.delete_action, self.undo_action):
            toolbar.addAction(action)
        toolbar.addSeparator()
        for action in (self.search_action, self.tree_action, self.bin_action, self.properties_action):
            toolbar.addAction(action)
        self.addToolBar(toolbar)

        # Address bar and quick filter.
        self.address = QLineEdit()
        self.address.setPlaceholderText("Type a folder path and press Enter")
        self.address.returnPressed.connect(self._address_entered)
        self.filter_edit = QLineEdit()
        self.filter_edit.setPlaceholderText("Filter this folder...")
        self.filter_edit.setClearButtonEnabled(True)
        self.filter_edit.setMaximumWidth(260)
        bar = QHBoxLayout()
        bar.setContentsMargins(8, 8, 8, 4)
        bar.addWidget(self.address, 1)
        bar.addWidget(self.filter_edit)

        # Left side: quick access + folder tree.
        self.quick = QListWidget()
        self.quick.setMaximumHeight(210)
        self.quick.itemClicked.connect(lambda item: self.navigate(item.data(Qt.UserRole)))
        self.fs_model = QFileSystemModel(self)
        self.fs_model.setRootPath("")
        self.fs_model.setFilter(QDir.AllDirs | QDir.NoDotAndDotDot | QDir.Drives)
        self.folder_tree = QTreeView()
        self.folder_tree.setModel(self.fs_model)
        for column in (1, 2, 3):
            self.folder_tree.hideColumn(column)
        self.folder_tree.setHeaderHidden(True)
        self.folder_tree.setIndentation(14)
        # Size the column to the names and scroll sideways, instead of cutting deep folder names to "4...".
        self.folder_tree.header().setStretchLastSection(False)
        self.folder_tree.header().setSectionResizeMode(0, QHeaderView.ResizeToContents)
        self.folder_tree.clicked.connect(lambda index: self.navigate(self.fs_model.filePath(index)))
        left = QWidget()
        left_layout = QVBoxLayout(left)
        left_layout.setContentsMargins(8, 4, 0, 8)
        left_layout.addWidget(self._heading("Quick access"))
        left_layout.addWidget(self.quick)
        left_layout.addWidget(self._heading("Folders"))
        left_layout.addWidget(self.folder_tree, 1)

        # Right side: the file list.
        self.model = FileTableModel(self.icons, self)
        self.proxy = FileSortProxy(self)
        self.proxy.setSourceModel(self.model)
        self.filter_edit.textChanged.connect(self._apply_filter)
        self.table = QTableView()
        self.table.setModel(self.proxy)
        self.table.setSortingEnabled(True)
        self.table.sortByColumn(NAME, Qt.AscendingOrder)
        self.table.setSelectionBehavior(QAbstractItemView.SelectRows)
        self.table.setSelectionMode(QAbstractItemView.ExtendedSelection)
        self.table.setEditTriggers(QAbstractItemView.NoEditTriggers)
        self.table.setShowGrid(False)
        self.table.setAlternatingRowColors(True)
        self.table.setWordWrap(False)
        self.table.verticalHeader().setVisible(False)
        self.table.verticalHeader().setDefaultSectionSize(26)
        self.table.setIconSize(QSize(18, 18))
        header = self.table.horizontalHeader()
        header.setSectionResizeMode(QHeaderView.Interactive)
        header.setStretchLastSection(True)
        for column, width in enumerate((360, 90, 130, 140)):
            self.table.setColumnWidth(column, width)
        # `activated` covers both double-click and Enter.
        self.table.activated.connect(lambda _: self.open_selected())
        self.table.setContextMenuPolicy(Qt.CustomContextMenu)
        self.table.customContextMenuRequested.connect(self._context_menu)
        self.table.selectionModel().selectionChanged.connect(lambda *_: self._update_state())
        right = QWidget()
        right_layout = QVBoxLayout(right)
        right_layout.setContentsMargins(0, 4, 8, 8)
        self.empty_label = QLabel("This folder is empty.")
        self.empty_label.setProperty("muted", True)
        self.empty_label.setAlignment(Qt.AlignCenter)
        right_layout.addWidget(self.table, 1)
        right_layout.addWidget(self.empty_label)

        splitter = QSplitter()
        splitter.addWidget(left)
        splitter.addWidget(right)
        splitter.setStretchFactor(1, 1)
        splitter.setSizes([260, 940])

        central = QWidget()
        layout = QVBoxLayout(central)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(0)
        layout.addLayout(bar)
        layout.addWidget(splitter, 1)
        self.setCentralWidget(central)

        self.status_items = QLabel()
        self.status_selection = QLabel()
        self.status_busy = QProgressBar()
        self.status_busy.setRange(0, 0)
        self.status_busy.setMaximumWidth(140)
        self.status_busy.setMaximumHeight(12)
        self.status_busy.setTextVisible(False)
        self.status_busy.hide()
        self.status_bin = QLabel()
        self.statusBar().addWidget(self.status_items)
        self.statusBar().addWidget(self.status_selection, 1)
        self.statusBar().addPermanentWidget(self.status_busy)
        self.statusBar().addPermanentWidget(self.status_bin)

    @staticmethod
    def _heading(text):
        label = QLabel(text)
        label.setProperty("heading", True)
        return label

    def _build_menus(self):
        menus = (
            ("&File", [self.new_file_action, self.new_folder_action, None, self.open_action, self.edit_action,
                       self.open_default_action, self.show_in_explorer_action, None, self.properties_action,
                       None, self.exit_action]),
            ("&Edit", [self.undo_action, None, self.cut_action, self.copy_action, self.paste_action, None,
                       self.rename_action, self.delete_action, self.delete_perm_action, None, self.select_all_action]),
            ("&View", [self.refresh_action, self.hidden_action, None, self.back_action, self.forward_action,
                       self.up_action, self.address_focus_action, self.filter_focus_action]),
            ("&Tools", [self.search_action, self.tree_action, self.bin_action]),
            ("&Help", [self.shortcuts_action, self.about_action]),
        )
        for title, actions in menus:
            menu = self.menuBar().addMenu(title)
            for action in actions:
                if action is None:
                    menu.addSeparator()
                else:
                    menu.addAction(action)

    def _fill_quick_access(self):
        self.quick.clear()
        style = self.style()
        places = [("Home", os.path.expanduser("~"))]
        for name in ("Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"):
            path = _known_folder(name)
            if path:
                places.append((name, path))
        places += [(f"Drive {d[:2]}", d) for d in _drives()]
        for name, path in places:
            icon = style.standardIcon(QStyle.SP_DriveHDIcon if name.startswith("Drive") else QStyle.SP_DirIcon)
            item = QListWidgetItem(icon, name)
            item.setData(Qt.UserRole, path)
            item.setToolTip(path)
            self.quick.addItem(item)
        recent = [p for p in self.nav.recent_folders()[1:6] if p not in {p for _, p in places}]
        for path in recent:
            item = QListWidgetItem(style.standardIcon(QStyle.SP_DirClosedIcon), f"Recent: {os.path.basename(path) or path}")
            item.setData(Qt.UserRole, path)
            item.setToolTip(path)
            self.quick.addItem(item)

    # ----- navigation --------------------------------------------------------

    def navigate(self, path, record=True, select=None):
        """Show the contents of `path`. `select` is a list of paths to highlight afterwards."""
        path = os.path.normpath(path)
        if not os.path.isdir(path):
            QMessageBox.warning(self, APP_NAME, f"The folder '{path}' does not exist.")
            self.address.setText(self.nav.current)
            return False
        try:
            items = self.ops.list_dir(path, show_hidden=self.show_hidden)
        except FileOpError as e:
            QMessageBox.warning(self, APP_NAME, str(e))
            self.address.setText(self.nav.current)
            return False
        if record:
            self.nav.visit(path)
        else:
            self.nav.current = path
        if self.watcher.directories():
            self.watcher.removePaths(self.watcher.directories())
        self.watcher.addPath(path)

        if path != self._shown_path or items != self.model.items():
            # A watcher refresh with nothing changed must not reset the list (scroll, focus, selection).
            self.model.set_items(items)
            self._shown_path = path
        self.address.setText(path)
        self.setWindowTitle(f"{os.path.basename(path) or path} - {APP_NAME}")
        tree_index = self.fs_model.index(path)
        if tree_index.isValid():
            self.folder_tree.setCurrentIndex(tree_index)
            self.folder_tree.scrollTo(tree_index)
        self._fill_quick_access()
        if select:
            self._select_paths(select)
        self._update_state()
        return True

    def refresh(self):
        selected = [i.path for i in self.selected_items()]
        if not os.path.isdir(self.nav.current):
            # The open folder was deleted or renamed elsewhere; climb to the nearest one that exists.
            parent = self.nav.current
            while parent and not os.path.isdir(parent):
                new_parent = os.path.dirname(parent)
                if new_parent == parent:
                    parent = os.path.expanduser("~")
                    break
                parent = new_parent
            self.navigate(parent)
            return
        self.navigate(self.nav.current, record=False, select=selected)
        if self.search_dialog:
            self.search_dialog.invalidate()

    def go_back(self):
        path = self.nav.back()
        if path:
            self.navigate(path, record=False)

    def go_forward(self):
        path = self.nav.forward()
        if path:
            self.navigate(path, record=False)

    def go_up(self):
        parent = os.path.dirname(self.nav.current.rstrip("\\/")) if not self._is_drive_root() else None
        if parent and parent != self.nav.current:
            self.navigate(parent, select=[self.nav.current])

    def _is_drive_root(self):
        return os.path.dirname(self.nav.current) == self.nav.current

    def show_path(self, path):
        """Open the folder holding `path` and select it (used by search and tree view results)."""
        parent = os.path.dirname(path)
        if parent and parent != path:
            self.navigate(parent, select=[path])
        else:
            self.navigate(path)  # a drive root has no parent
        self.activateWindow()

    def _address_entered(self):
        text = os.path.expandvars(os.path.expanduser(self.address.text().strip().strip('"')))
        if os.path.isfile(text):
            self.show_path(text)
        else:
            self.navigate(text)

    def _focus_address(self):
        self.address.setFocus()
        self.address.selectAll()

    def _apply_filter(self, text):
        self.proxy.setFilterFixedString(text)
        self._update_state()

    def keyPressEvent(self, event):
        if event.key() == Qt.Key_Backspace and self.table.hasFocus():
            self.go_up()
            return
        super().keyPressEvent(event)

    # ----- selection ---------------------------------------------------------

    def selected_items(self):
        rows = self.table.selectionModel().selectedRows()
        return [self.proxy.data(index, INFO_ROLE) for index in rows]

    def _select_paths(self, paths):
        wanted = {os.path.normcase(os.path.normpath(p)) for p in paths}
        selection = self.table.selectionModel()
        selection.clearSelection()
        first = None
        for row in range(self.proxy.rowCount()):
            index = self.proxy.index(row, 0)
            info = self.proxy.data(index, INFO_ROLE)
            if os.path.normcase(info.path) in wanted:
                selection.select(index, QItemSelectionModel.Select | QItemSelectionModel.Rows)
                first = first or index
        if first is not None:
            self.table.setCurrentIndex(first)
            self.table.scrollTo(first)
            selection.select(first, QItemSelectionModel.Select | QItemSelectionModel.Rows)

    def select_all(self):
        if self.address.hasFocus() or self.filter_edit.hasFocus():
            QApplication.focusWidget().selectAll()
        else:
            self.table.selectAll()

    def _update_state(self):
        items = self.selected_items()
        busy = bool(self.task and self.task.is_running())
        has_one = len(items) == 1
        has_any = bool(items)
        self.back_action.setEnabled(self.nav.can_go_back())
        self.forward_action.setEnabled(self.nav.can_go_forward())
        self.up_action.setEnabled(not self._is_drive_root())
        for action in (self.cut_action, self.copy_action, self.delete_action, self.delete_perm_action):
            action.setEnabled(has_any and not busy)
        self.rename_action.setEnabled(has_one and not busy)
        self.open_action.setEnabled(has_one)
        self.edit_action.setEnabled(has_one and not items[0].is_dir)
        self.open_default_action.setEnabled(has_one)
        self.paste_action.setEnabled(bool(self.clipboard) and not busy)
        self.new_file_action.setEnabled(not busy)
        self.new_folder_action.setEnabled(not busy)
        self.undo_action.setEnabled(self.ops.can_undo() and not busy)
        description = self.ops.undo_description()
        self.undo_action.setText(f"Undo {description}" if description else "Undo")
        self.undo_action.setToolTip(f"Undo: {description} (Ctrl+Z)" if description else "Nothing to undo")
        self.undo_action.setIconText("Undo")

        total = self.model.rowCount()
        shown = self.proxy.rowCount()
        folders = sum(1 for i in self.model.items() if i.is_dir)
        text = f"{total} items ({folders} folders, {total - folders} files)"
        if shown != total:
            text += f"  ·  {shown} match the filter"
        self.status_items.setText(text)
        if items:
            size = sum(i.size for i in items if not i.is_dir)
            self.status_selection.setText(f"{len(items)} selected" + (f"  ·  {format_size(size)}" if size else ""))
        else:
            self.status_selection.setText("")
        self.status_bin.setText(f"Recycle Bin: {len(self.ops.bin)} item(s)")
        self.empty_label.setVisible(total == 0)

    # ----- opening -----------------------------------------------------------

    def open_selected(self):
        items = self.selected_items()
        if len(items) != 1:
            return
        info = items[0]
        if info.is_dir:
            self.navigate(info.path)
        elif info.extension in TEXT_EXTENSIONS:
            self.edit_selected()
        else:
            self.open_with_default_app()

    def edit_selected(self):
        items = self.selected_items()
        if len(items) != 1 or items[0].is_dir:
            return
        try:
            dialog = EditorDialog(self.ops, items[0].path, self)
        except FileOpError as e:
            answer = QMessageBox.question(self, APP_NAME, f"{e}\n\nOpen it with its default app instead?")
            if answer == QMessageBox.Yes:
                self.open_with_default_app()
            return
        dialog.setAttribute(Qt.WA_DeleteOnClose)
        dialog.finished.connect(lambda _: self.refresh())
        dialog.show()

    def open_with_default_app(self):
        items = self.selected_items()
        if len(items) == 1 and not QDesktopServices.openUrl(QUrl.fromLocalFile(items[0].path)):
            QMessageBox.warning(self, APP_NAME, "Windows could not find an app to open this file.")

    def show_in_explorer(self):
        items = self.selected_items()
        if items:
            # Open the containing folder with the item highlighted, as Windows does.
            subprocess.Popen(["explorer", "/select,", os.path.normpath(items[0].path)])
        else:
            QDesktopServices.openUrl(QUrl.fromLocalFile(self.nav.current))

    # ----- creating and renaming --------------------------------------------

    def _ask_name(self, title, label, default, select_stem=True):
        dialog = QInputDialog(self)
        dialog.setWindowTitle(title)
        dialog.setLabelText(label)
        dialog.setTextValue(default)
        dialog.resize(420, dialog.height())
        line = dialog.findChild(QLineEdit)
        if line and select_stem:
            stem = os.path.splitext(default)[0] if "." in default[1:] else default
            QTimer.singleShot(0, lambda: line.setSelection(0, len(stem)))
        return dialog.textValue() if dialog.exec() else None

    def _name_loop(self, title, label, default, operation, select_stem=True):
        """Ask for a name and run `operation(name)`. On a bad name, explain and ask again
        with what was typed, so the user can fix it instead of starting over."""
        name = default
        while True:
            name = self._ask_name(title, label, name, select_stem)
            if name is None:
                return None
            try:
                return operation(name)
            except FileOpError as e:
                QMessageBox.warning(self, title, str(e))

    def new_file(self):
        default = os.path.basename(unique_path(self.nav.current, "New Text Document.txt"))
        folder = self.nav.current
        path = self._name_loop("New File", "Name of the new file (include the extension, e.g. notes.txt):",
                               default, lambda name: self.ops.create_file(folder, name))
        if path:
            self.navigate(self.nav.current, record=False, select=[path])

    def new_folder(self):
        default = os.path.basename(unique_path(self.nav.current, "New folder"))
        folder = self.nav.current
        path = self._name_loop("New Folder", "Name of the new folder:", default,
                               lambda name: self.ops.create_folder(folder, name), select_stem=False)
        if path:
            self.navigate(self.nav.current, record=False, select=[path])

    def rename(self):
        items = self.selected_items()
        if len(items) != 1:
            return
        info = items[0]
        new_path = self._name_loop("Rename", f"New name for '{info.name}':", info.name,
                                   lambda name: self.ops.rename(info.path, name), select_stem=not info.is_dir)
        if new_path:
            self.navigate(self.nav.current, record=False, select=[new_path])

    # ----- clipboard ---------------------------------------------------------

    def copy(self):
        self._set_clipboard(cut=False)

    def cut(self):
        self._set_clipboard(cut=True)

    def _set_clipboard(self, cut):
        items = self.selected_items()
        if not items:
            return
        self.clipboard = [i.path for i in items]
        self.clipboard_cut = cut
        verb = "Cut" if cut else "Copied"
        self.statusBar().showMessage(f"{verb} {len(items)} item(s). Open a folder and press Ctrl+V to paste.", 5000)
        self._update_state()

    def paste(self):
        sources = [p for p in self.clipboard if os.path.exists(p)]
        if not sources:
            self.clipboard = []
            self._update_state()
            return
        dest = self.nav.current
        if self.clipboard_cut:
            self.clipboard = []
            self._run("Moving...", lambda t: self.ops.move(sources, dest))
        else:
            self._run("Copying...", lambda t: self.ops.copy(sources, dest))

    # ----- deleting and undo -------------------------------------------------

    def delete(self):
        items = self.selected_items()
        if not items:
            return
        what = f"'{items[0].name}'" if len(items) == 1 else f"these {len(items)} items"
        answer = QMessageBox.question(self, "Delete", f"Move {what} to the Recycle Bin?\nYou can restore them later.")
        if answer == QMessageBox.Yes:
            paths = [i.path for i in items]
            self._run("Deleting...", lambda t: self.ops.delete(paths))

    def delete_permanently(self):
        items = self.selected_items()
        if not items:
            return
        what = f"'{items[0].name}'" if len(items) == 1 else f"these {len(items)} items"
        answer = QMessageBox.warning(
            self, "Delete permanently", f"Permanently delete {what}?\nThis skips the Recycle Bin and cannot be undone.",
            QMessageBox.Yes | QMessageBox.No, QMessageBox.No,
        )
        if answer == QMessageBox.Yes:
            paths = [i.path for i in items]
            self._run("Deleting...", lambda t: ([], self.ops.delete_permanently(paths)))

    def undo(self):
        if self.ops.can_undo():
            self._run("Undoing...", lambda t: ([], [], self.ops.undo()))

    def _run(self, busy_text, fn):
        """Run a file operation in the background, then refresh and report errors.

        `fn` returns (new paths, error messages) or (_, _, done message).
        """
        if self.task and self.task.is_running():
            return
        self.task = Task(fn, self)
        self.task.finished.connect(self._task_done)
        self.task.failed.connect(self._task_failed)
        self.status_busy.show()
        self.statusBar().showMessage(busy_text)
        self.task.start()
        self._update_state()

    def _task_done(self, result):
        self.status_busy.hide()
        self.statusBar().clearMessage()
        new_paths = [p for p in result[0] if isinstance(p, str)]  # delete returns bin entries, not paths
        errors = result[1]
        self.refresh()
        if new_paths:
            self._select_paths(new_paths)
        if len(result) == 3:
            self.statusBar().showMessage(f"Undone: {result[2]}", 5000)
        if errors:
            QMessageBox.warning(self, APP_NAME, "Some items could not be processed:\n\n" + "\n".join(errors[:15]))
        self._update_state()

    def _task_failed(self, message):
        self.status_busy.hide()
        self.statusBar().clearMessage()
        self.refresh()
        QMessageBox.warning(self, APP_NAME, message)

    # ----- tools -------------------------------------------------------------

    def properties(self):
        items = self.selected_items()
        path = items[0].path if len(items) == 1 else self.nav.current
        try:
            dialog = PropertiesDialog(self.ops, path, self)
        except FileOpError as e:
            QMessageBox.warning(self, APP_NAME, str(e))
            return
        if dialog.exec():
            self.refresh()

    def open_search(self):
        if self.search_dialog is None:
            # No parent: a separate window the main window can sit in front of.
            self.search_dialog = SearchDialog(self.nav.current)
            self.search_dialog.open_location.connect(self.show_path)
        else:
            self.search_dialog.root_edit.setText(self.nav.current)
        self.search_dialog.show()
        self.search_dialog.raise_()
        self.search_dialog.activateWindow()
        self.search_dialog.name_edit.setFocus()

    def open_tree_view(self, root=None):
        dialog = TreeViewDialog(root or self.nav.current)  # separate window, like Search
        dialog.open_location.connect(self.show_path)
        dialog.setAttribute(Qt.WA_DeleteOnClose)
        dialog.destroyed.connect(lambda: self.tree_dialogs.remove(dialog) if dialog in self.tree_dialogs else None)
        self.tree_dialogs.append(dialog)
        dialog.show()

    def open_tree_view_selected(self):
        items = self.selected_items()
        if len(items) == 1 and items[0].is_dir:
            self.open_tree_view(items[0].path)

    def open_recycle_bin(self):
        dialog = RecycleBinDialog(self.ops, self)
        dialog.changed.connect(self.refresh)
        dialog.exec()
        self._update_state()

    def toggle_hidden(self, checked):
        self.show_hidden = checked
        self.settings.setValue("show_hidden", checked)
        self.refresh()

    def about(self):
        QMessageBox.about(
            self, f"About {APP_NAME}",
            f"<h3>{APP_NAME} {APP_VERSION}</h3>"
            "<p>File System Directories and File Management.</p>"
            "<p>Create, open, edit, rename, copy, move, delete and restore files and folders, "
            "search by name, type, size and date, and see where your disk space goes.</p>",
        )

    # ----- context menu ------------------------------------------------------

    def _context_menu(self, pos):
        index = self.table.indexAt(pos)
        if not index.isValid():
            self.table.clearSelection()
        menu = QMenu(self)
        items = self.selected_items()
        if items:
            if len(items) == 1:
                menu.addAction(self.open_action)
                if not items[0].is_dir:
                    menu.addAction(self.edit_action)
                menu.addAction(self.open_default_action)
                menu.addSeparator()
            menu.addActions([self.cut_action, self.copy_action])
            if self.clipboard:
                menu.addAction(self.paste_action)
            menu.addSeparator()
            if len(items) == 1:
                menu.addAction(self.rename_action)
            menu.addActions([self.delete_action, self.delete_perm_action])
            menu.addSeparator()
            if len(items) == 1 and items[0].is_dir:
                menu.addAction(self.tree_selected_action)
            menu.addAction(self.show_in_explorer_action)
            menu.addAction(self.properties_action)
        else:
            menu.addActions([self.new_file_action, self.new_folder_action])
            menu.addSeparator()
            menu.addAction(self.paste_action)
            if self.ops.can_undo():
                menu.addAction(self.undo_action)
            menu.addSeparator()
            menu.addActions([self.refresh_action, self.search_action, self.tree_action, self.properties_action])
        menu.exec(self.table.viewport().mapToGlobal(pos))

    # ----- closing -----------------------------------------------------------

    def closeEvent(self, event):
        if self.task and self.task.is_running():
            QMessageBox.information(self, APP_NAME, "Please wait for the current operation to finish.")
            event.ignore()
            return
        self.settings.setValue("geometry", self.saveGeometry())
        self.settings.setValue("last_folder", self.nav.current)
        # Search and Tree View are separate windows; close them with the app.
        for dialog in list(self.tree_dialogs) + ([self.search_dialog] if self.search_dialog else []):
            dialog.close()
        event.accept()
