"""Every operation on real files and folders goes through FileOperations.

Each change that can be reversed records an Action on a bounded undo stack,
so Ctrl+Z can take back creates, renames, copies, moves and deletes.
"""

import os
import shutil
import stat
import sys
from dataclasses import dataclass

from .datastructures import BoundedStack
from .recycle_bin import RecycleBin, path_size
from .utils import file_type, is_inside, unique_path, validate_name

UNDO_LIMIT = 50
MAX_EDITABLE_BYTES = 5 * 1024 * 1024  # text files bigger than 5 MB open in their default app instead
FILE_ATTRIBUTE_HIDDEN = 0x2


class FileOpError(Exception):
    """An operation failed; the message is written to be shown to the user as is."""


@dataclass
class FileInfo:
    name: str
    path: str
    is_dir: bool
    size: int  # 0 for folders; use folder_size() for the real total
    modified: float
    created: float
    accessed: float
    readonly: bool
    hidden: bool

    @property
    def type_name(self):
        return file_type(self.path, self.is_dir)

    @property
    def extension(self):
        return "" if self.is_dir else os.path.splitext(self.name)[1].lower()


@dataclass
class Action:
    """One reversible change. `undo` is called to take it back."""

    description: str
    undo: object  # callable with no arguments


def _info_from_stat(name, path, st):
    is_dir = stat.S_ISDIR(st.st_mode)
    attrs = getattr(st, "st_file_attributes", 0)
    return FileInfo(
        name=name,
        path=path,
        is_dir=is_dir,
        size=0 if is_dir else st.st_size,
        modified=st.st_mtime,
        created=getattr(st, "st_birthtime", st.st_ctime),
        accessed=st.st_atime,
        readonly=not (st.st_mode & stat.S_IWRITE),
        hidden=bool(attrs & FILE_ATTRIBUTE_HIDDEN),
    )


def _friendly(error, path):
    """Turn an OSError into a sentence a user can act on."""
    name = os.path.basename(path) or path
    if isinstance(error, PermissionError):
        return f"Access denied to '{name}'. It may be open in another program, read-only, or need administrator rights."
    if isinstance(error, FileNotFoundError):
        return f"'{name}' no longer exists."
    if isinstance(error, FileExistsError):
        return f"'{name}' already exists."
    return f"Could not complete the operation on '{name}': {error.strerror or error}"


class FileOperations:
    def __init__(self, recycle_bin=None, undo_limit=UNDO_LIMIT):
        self.bin = recycle_bin if recycle_bin is not None else RecycleBin()
        self._undo = BoundedStack(undo_limit)

    # ----- reading ---------------------------------------------------------

    def list_dir(self, folder, show_hidden=False):
        """The files and folders directly inside `folder`, folders first."""
        try:
            entries = list(os.scandir(folder))
        except OSError as e:
            raise FileOpError(_friendly(e, folder)) from e
        items = []
        for entry in entries:
            try:
                info = _info_from_stat(entry.name, entry.path, entry.stat())
            except OSError:
                continue  # broken link or a file we may not even stat; skip it
            if info.hidden and not show_hidden:
                continue
            items.append(info)
        items.sort(key=lambda i: (not i.is_dir, i.name.lower()))
        return items

    def get_info(self, path):
        try:
            return _info_from_stat(os.path.basename(path) or path, path, os.stat(path))
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e

    def folder_size(self, path):
        return path_size(path)

    def read_text(self, path):
        """Read a text file for the built-in editor."""
        try:
            if os.path.getsize(path) > MAX_EDITABLE_BYTES:
                raise FileOpError("This file is too large for the built-in editor (over 5 MB).")
            with open(path, "rb") as f:
                data = f.read()
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e
        if b"\x00" in data[:8192]:
            raise FileOpError("This is not a text file, so it cannot be opened in the editor.")
        for encoding in ("utf-8-sig", "cp1252"):
            try:
                return data.decode(encoding)
            except UnicodeDecodeError:
                continue
        return data.decode("latin-1")

    def write_text(self, path, text):
        try:
            with open(path, "w", encoding="utf-8", newline="") as f:
                f.write(text)
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e

    # ----- creating --------------------------------------------------------

    def create_file(self, folder, name, content=""):
        path = self._new_path(folder, name)
        try:
            with open(path, "x", encoding="utf-8", newline="") as f:
                f.write(content)
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e
        self._record(f"Create file '{name}'", lambda: self._undo_create(path))
        return path

    def create_folder(self, folder, name):
        path = self._new_path(folder, name)
        try:
            os.mkdir(path)
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e
        self._record(f"Create folder '{name}'", lambda: self._undo_create(path))
        return path

    def _undo_create(self, path):
        # Undoing a create sends the item to the recycle bin, so nothing typed into it is lost.
        if os.path.exists(path):
            self.bin.delete(path)

    def _new_path(self, folder, name):
        error = validate_name(name)
        if error:
            raise FileOpError(error)
        path = os.path.join(folder, name.strip())
        if os.path.exists(path):
            raise FileOpError(f"'{name.strip()}' already exists in this folder.")
        return path

    # ----- renaming --------------------------------------------------------

    def rename(self, path, new_name):
        error = validate_name(new_name)
        if error:
            raise FileOpError(error)
        new_name = new_name.strip()
        old_name = os.path.basename(path)
        if new_name == old_name:
            return path
        new_path = os.path.join(os.path.dirname(path), new_name)
        # A case-only rename (a.txt -> A.txt) is the same file on Windows, so allow it.
        if os.path.exists(new_path) and os.path.normcase(new_path) != os.path.normcase(path):
            raise FileOpError(f"'{new_name}' already exists in this folder.")
        try:
            os.rename(path, new_path)
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e
        self._record(f"Rename '{old_name}' to '{new_name}'", lambda: os.rename(new_path, path))
        return new_path

    # ----- copying and moving ----------------------------------------------

    def copy(self, paths, dest_folder):
        """Copy files/folders into `dest_folder`. Returns (new paths, error messages)."""
        created, errors = [], []
        for src in paths:
            if os.path.isdir(src) and is_inside(dest_folder, src):
                errors.append(f"Cannot copy '{os.path.basename(src)}' into itself.")
                continue
            target = unique_path(dest_folder, os.path.basename(src))
            try:
                if os.path.isdir(src):
                    shutil.copytree(src, target)
                else:
                    shutil.copy2(src, target)
                created.append(target)
            except (OSError, shutil.Error) as e:
                errors.append(_friendly(e, src) if isinstance(e, OSError) else str(e))
        if created:
            self._record(
                f"Copy {len(created)} item(s)",
                lambda: [self.bin.delete(p) for p in created if os.path.exists(p)],
            )
        return created, errors

    def move(self, paths, dest_folder):
        """Move files/folders into `dest_folder`. Returns (new paths, error messages)."""
        moved, errors = [], []  # moved holds (old path, new path) pairs
        for src in paths:
            if os.path.normcase(os.path.dirname(os.path.abspath(src))) == os.path.normcase(os.path.abspath(dest_folder)):
                continue  # already there
            if os.path.isdir(src) and is_inside(dest_folder, src):
                errors.append(f"Cannot move '{os.path.basename(src)}' into itself.")
                continue
            target = unique_path(dest_folder, os.path.basename(src))
            try:
                shutil.move(src, target)
                moved.append((src, target))
            except OSError as e:
                errors.append(_friendly(e, src))
        if moved:
            self._record(f"Move {len(moved)} item(s)", lambda: self._undo_move(moved))
        return [new for _old, new in moved], errors

    def _undo_move(self, moved):
        for old, new in reversed(moved):
            if os.path.exists(new):
                shutil.move(new, unique_path(os.path.dirname(old), os.path.basename(old)))

    # ----- deleting --------------------------------------------------------

    def delete(self, paths):
        """Send items to the recycle bin. Returns (bin entries, error messages)."""
        entries, errors = [], []
        for path in paths:
            try:
                entries.append(self.bin.delete(path))
            except OSError as e:
                errors.append(_friendly(e, path))
        if entries:
            ids = [e.id for e in entries]
            self._record(f"Delete {len(entries)} item(s)", lambda: self._restore_from_bin(ids))
        return entries, errors

    def _restore_from_bin(self, ids):
        # Items may have been restored or purged from the Recycle Bin window since the delete.
        remaining = [i for i in ids if i in self.bin]
        if not remaining:
            raise FileOpError("The deleted items are no longer in the Recycle Bin.")
        for entry_id in remaining:
            self.bin.restore(entry_id)

    def delete_permanently(self, paths):
        """Delete items for good, skipping the recycle bin. Cannot be undone."""
        errors = []
        for path in paths:
            try:
                if os.path.isdir(path):
                    _rmtree(path)
                else:
                    _make_writable(path)
                    os.remove(path)
            except OSError as e:
                errors.append(_friendly(e, path))
        return errors

    # ----- attributes ------------------------------------------------------

    def set_readonly(self, path, readonly):
        try:
            mode = os.stat(path).st_mode
            os.chmod(path, (mode & ~stat.S_IWRITE) if readonly else (mode | stat.S_IWRITE))
        except OSError as e:
            raise FileOpError(_friendly(e, path)) from e

    # ----- undo ------------------------------------------------------------

    def _record(self, description, undo):
        self._undo.push(Action(description, undo))

    def can_undo(self):
        return not self._undo.is_empty()

    def undo_description(self):
        action = self._undo.peek()
        return action.description if action else None

    def undo(self):
        """Reverse the most recent action. Returns its description."""
        if self._undo.is_empty():
            raise FileOpError("There is nothing to undo.")
        action = self._undo.pop()
        try:
            action.undo()
        except FileOpError:
            raise
        except (OSError, KeyError) as e:
            raise FileOpError(f"Could not undo '{action.description}': {e}") from e
        return action.description


def _make_writable(path):
    try:
        os.chmod(path, os.stat(path).st_mode | stat.S_IWRITE)
    except OSError:
        pass


def _clear_readonly_and_retry(func, path, _error):
    # rmtree cannot remove read-only files on Windows; clear the flag and try once more.
    _make_writable(path)
    func(path)


def _rmtree(path):
    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=_clear_readonly_and_retry)
    else:
        shutil.rmtree(path, onerror=_clear_readonly_and_retry)
