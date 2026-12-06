"""Start the File Manager.

    python main.py                 open the last folder used (or your home folder)
    python main.py "D:\\Projects"   open a specific folder
"""

import os
import sys

from PySide6.QtCore import Qt
from PySide6.QtWidgets import QApplication, QMessageBox

from filemanager import APP_NAME
from filemanager.core.fs_ops import FileOperations
from filemanager.core.recycle_bin import RecycleBin
from filemanager.ui.main_window import MainWindow
from filemanager.ui.style import STYLESHEET


def main():
    app = QApplication(sys.argv)
    app.setApplicationName(APP_NAME)
    # The stylesheet is a light theme, so keep Windows dark mode from mixing in dark menus and checkboxes.
    if hasattr(Qt, "ColorScheme"):
        app.styleHints().setColorScheme(Qt.ColorScheme.Light)
    app.setStyle("Fusion")
    app.setStyleSheet(STYLESHEET)

    try:
        ops = FileOperations(RecycleBin())
    except OSError as e:
        QMessageBox.critical(None, APP_NAME, f"Could not set up the Recycle Bin folder:\n{e}")
        return 1

    start = sys.argv[1] if len(sys.argv) > 1 and os.path.isdir(sys.argv[1]) else None
    window = MainWindow(ops, start)
    window.show()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
