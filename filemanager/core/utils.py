"""Small helpers shared by the core and the GUI."""

import os
import re
from datetime import datetime

# Characters Windows does not allow in file or folder names.
INVALID_NAME_CHARS = '<>:"/\\|?*'

# Names Windows reserves for devices, with or without an extension.
RESERVED_NAMES = {
    "CON", "PRN", "AUX", "NUL",
    *(f"COM{i}" for i in range(1, 10)),
    *(f"LPT{i}" for i in range(1, 10)),
}

SIZE_UNITS = ["B", "KB", "MB", "GB", "TB"]


def format_size(size_bytes):
    """Turn a byte count into a short readable string, e.g. 1536 -> '1.5 KB'."""
    if size_bytes is None:
        return ""
    size = float(size_bytes)
    for unit in SIZE_UNITS:
        if size < 1024 or unit == SIZE_UNITS[-1]:
            return f"{int(size)} {unit}" if unit == "B" else f"{size:.1f} {unit}"
        size /= 1024
    return f"{size_bytes} B"


def format_time(timestamp):
    """Turn a POSIX timestamp into 'dd-mm-yyyy hh:mm'."""
    if timestamp is None:
        return ""
    return datetime.fromtimestamp(timestamp).strftime("%d-%m-%Y %H:%M")


def validate_name(name):
    """Return an error message if `name` cannot be used as a file or folder name, else None."""
    name = name.strip() if name else ""
    if not name:
        return "Name cannot be empty."
    if name in (".", ".."):
        return "'.' and '..' are not valid names."
    bad = [c for c in name if c in INVALID_NAME_CHARS or ord(c) < 32]
    if bad:
        return f"Name cannot contain any of these characters: {INVALID_NAME_CHARS}"
    if name.endswith((".", " ")):
        return "Name cannot end with a dot or a space."
    if name.split(".")[0].upper() in RESERVED_NAMES:
        return f"'{name}' is a name reserved by Windows."
    if len(name) > 255:
        return "Name is too long (maximum 255 characters)."
    return None


def file_type(path, is_dir):
    """A short description of the item, shown in the Type column."""
    if is_dir:
        return "Folder"
    ext = os.path.splitext(path)[1]
    return f"{ext[1:].upper()} File" if ext else "File"


def unique_path(folder, name):
    """Return a path in `folder` for `name` that does not exist yet.

    'report.txt' becomes 'report (2).txt', 'report (3).txt', ... if needed.
    """
    candidate = os.path.join(folder, name)
    if not os.path.exists(candidate):
        return candidate
    stem, ext = os.path.splitext(name)
    if os.path.isdir(candidate):
        stem, ext = name, ""
    match = re.match(r"^(.*) \((\d+)\)$", stem)
    if match:
        stem = match.group(1)
    counter = 2
    while True:
        candidate = os.path.join(folder, f"{stem} ({counter}){ext}")
        if not os.path.exists(candidate):
            return candidate
        counter += 1


def is_inside(path, folder):
    """True if `path` is `folder` itself or somewhere inside it."""
    path = os.path.normcase(os.path.abspath(path))
    folder = os.path.normcase(os.path.abspath(folder))
    return path == folder or path.startswith(folder.rstrip(os.sep) + os.sep)
