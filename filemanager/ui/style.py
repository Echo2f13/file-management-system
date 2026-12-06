"""Application look: Fusion style with a light, clean stylesheet."""

ACCENT = "#2563eb"

STYLESHEET = f"""
QMainWindow, QDialog {{ background: #f6f7f9; }}
QWidget {{ font-size: 10pt; color: #1f2937; }}

QMenuBar {{ background: #ffffff; border-bottom: 1px solid #e5e7eb; }}
QMenuBar::item {{ padding: 4px 10px; background: transparent; color: #1f2937; }}
QMenuBar::item:selected {{ background: #eef2ff; border-radius: 4px; }}

QToolBar {{
    background: #ffffff; border: none; border-bottom: 1px solid #e5e7eb;
    padding: 4px; spacing: 2px;
}}
QToolBar QToolButton {{ padding: 5px 8px; border-radius: 6px; }}
QToolBar QToolButton:hover {{ background: #eef2ff; }}
QToolBar QToolButton:pressed {{ background: #dbe4ff; }}
QToolBar QToolButton:disabled {{ color: #9ca3af; }}

QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox, QDateEdit {{
    background: #ffffff; border: 1px solid #d1d5db; border-radius: 6px; padding: 4px 8px;
}}
QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus, QDateEdit:focus {{
    border: 1px solid {ACCENT};
}}

QTableView, QTreeView, QListWidget, QTreeWidget, QTableWidget, QPlainTextEdit {{
    background: #ffffff; border: 1px solid #e5e7eb; border-radius: 6px;
    selection-background-color: #dbeafe; selection-color: #111827;
    alternate-background-color: #fafbfc;
}}
QTableView::item, QTreeView::item, QListWidget::item {{ padding: 3px; }}
QTableView::item:hover, QTreeView::item:hover, QListWidget::item:hover {{ background: #f1f5f9; }}
QHeaderView::section {{
    background: #f9fafb; border: none; border-bottom: 1px solid #e5e7eb;
    border-right: 1px solid #f0f1f3; padding: 5px 8px; font-weight: 600; color: #4b5563;
}}

QPushButton {{
    background: #ffffff; border: 1px solid #d1d5db; border-radius: 6px; padding: 6px 14px;
}}
QPushButton:hover {{ background: #f3f4f6; }}
QPushButton:disabled {{ color: #9ca3af; }}
QPushButton[primary="true"] {{ background: {ACCENT}; color: white; border: 1px solid {ACCENT}; }}
QPushButton[primary="true"]:hover {{ background: #1d4ed8; }}
QPushButton[danger="true"] {{ color: #b91c1c; }}

QLabel[heading="true"] {{ font-size: 11pt; font-weight: 600; color: #374151; padding: 6px 2px 2px 2px; }}
QLabel[muted="true"] {{ color: #6b7280; }}

QStatusBar {{ background: #ffffff; border-top: 1px solid #e5e7eb; }}
QStatusBar QLabel {{ padding: 0 8px; color: #4b5563; }}
QSplitter::handle {{ background: #f6f7f9; }}
QTabWidget::pane {{ border: 1px solid #e5e7eb; border-radius: 6px; background: #ffffff; }}
QTabBar::tab {{ padding: 6px 14px; border: none; }}
QTabBar::tab:selected {{ color: {ACCENT}; border-bottom: 2px solid {ACCENT}; }}
QMenu {{ background: #ffffff; border: 1px solid #e5e7eb; padding: 4px; }}
QMenu::item {{ padding: 5px 24px 5px 24px; border-radius: 4px; }}
QMenu::item:selected {{ background: #eef2ff; }}
QMenu::separator {{ height: 1px; background: #e5e7eb; margin: 4px 8px; }}
"""
