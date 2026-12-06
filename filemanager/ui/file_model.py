"""Table model behind the main file list, plus the sort/filter proxy and icon cache."""

import os

from PySide6.QtCore import QAbstractTableModel, QFileInfo, QModelIndex, QSortFilterProxyModel, Qt
from PySide6.QtWidgets import QFileIconProvider

from ..core.utils import format_size, format_time

COLUMNS = ["Name", "Size", "Type", "Date modified", "Date created"]
NAME, SIZE, TYPE, MODIFIED, CREATED = range(len(COLUMNS))

INFO_ROLE = Qt.UserRole + 1  # the FileInfo of a row
SORT_ROLE = Qt.UserRole + 2  # a value that sorts correctly (bytes, timestamps)

# These carry their own icon, so they cannot share one icon per extension.
OWN_ICON_EXTENSIONS = {".exe", ".lnk", ".ico", ".url", ".msi", ".scr"}


class IconCache:
    """Asking Windows for an icon is slow, so icons are cached per extension (a hash map)."""

    def __init__(self):
        self._provider = QFileIconProvider()
        self._folder = self._provider.icon(QFileIconProvider.Folder)
        self._cache = {}

    def icon_for(self, path, is_dir):
        if is_dir:
            return self._folder
        ext = os.path.splitext(path)[1].lower()
        key = path if ext in OWN_ICON_EXTENSIONS else ext
        icon = self._cache.get(key)
        if icon is None:
            icon = self._provider.icon(QFileInfo(path))
            self._cache[key] = icon
        return icon


class FileTableModel(QAbstractTableModel):
    def __init__(self, icons, parent=None):
        super().__init__(parent)
        self._icons = icons
        self._items = []

    def set_items(self, items):
        self.beginResetModel()
        self._items = list(items)
        self.endResetModel()

    def items(self):
        return self._items

    def rowCount(self, parent=QModelIndex()):
        return 0 if parent.isValid() else len(self._items)

    def columnCount(self, parent=QModelIndex()):
        return 0 if parent.isValid() else len(COLUMNS)

    def headerData(self, section, orientation, role=Qt.DisplayRole):
        if orientation == Qt.Horizontal and role == Qt.DisplayRole:
            return COLUMNS[section]
        if orientation == Qt.Horizontal and role == Qt.TextAlignmentRole and section == SIZE:
            return int(Qt.AlignRight | Qt.AlignVCenter)
        return None

    def data(self, index, role=Qt.DisplayRole):
        if not index.isValid():
            return None
        info = self._items[index.row()]
        col = index.column()
        if role == Qt.DisplayRole:
            if col == NAME:
                return info.name
            if col == SIZE:
                return "" if info.is_dir else format_size(info.size)
            if col == TYPE:
                return info.type_name
            if col == MODIFIED:
                return format_time(info.modified)
            if col == CREATED:
                return format_time(info.created)
        elif role == Qt.DecorationRole and col == NAME:
            return self._icons.icon_for(info.path, info.is_dir)
        elif role == Qt.TextAlignmentRole and col == SIZE:
            return int(Qt.AlignRight | Qt.AlignVCenter)
        elif role == Qt.ToolTipRole and col == NAME:
            flags = [f for f, on in (("read-only", info.readonly), ("hidden", info.hidden)) if on]
            return info.path + (f"\n({', '.join(flags)})" if flags else "")
        elif role == Qt.ForegroundRole and info.hidden:
            return Qt.gray
        elif role == INFO_ROLE:
            return info
        elif role == SORT_ROLE:
            return (info.name.lower(), info.size, info.type_name.lower(), info.modified, info.created)[col]
        return None


class FileSortProxy(QSortFilterProxyModel):
    """Sorts by the real value of each column, keeps folders above files,
    and hides rows whose name does not contain the quick-filter text."""

    def __init__(self, parent=None):
        super().__init__(parent)
        self.setSortRole(SORT_ROLE)
        self.setFilterCaseSensitivity(Qt.CaseInsensitive)
        self.setFilterKeyColumn(NAME)

    def lessThan(self, left, right):
        a = left.data(INFO_ROLE)
        b = right.data(INFO_ROLE)
        if a.is_dir != b.is_dir:
            # Folders first whichever way the column is sorted.
            return a.is_dir if self.sortOrder() == Qt.AscendingOrder else b.is_dir
        va, vb = left.data(SORT_ROLE), right.data(SORT_ROLE)
        if va == vb:
            return a.name.lower() < b.name.lower()
        return va < vb
