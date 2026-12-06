"""The app's own recycle bin: deleted items are moved here and can be restored later."""

import json
import os
import shutil
import time
import uuid
from dataclasses import asdict, dataclass

from .utils import unique_path


def default_bin_location():
    base = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~")
    return os.path.join(base, "FileManager", "RecycleBin")


def path_size(path):
    """Size of a file, or the total size of everything inside a folder."""
    if not os.path.isdir(path):
        return os.path.getsize(path)
    total = 0
    for root, _dirs, files in os.walk(path):
        for name in files:
            try:
                total += os.path.getsize(os.path.join(root, name))
            except OSError:
                pass  # file vanished or is locked; leave it out of the total
    return total


@dataclass
class BinEntry:
    id: str
    name: str
    original_path: str
    deleted_at: float
    size: int
    is_dir: bool


class RecycleBin:
    """Deleted items live in <location>/<id>/<name>; their details are kept in index.json.

    The entries are a dict keyed by id, so finding, restoring and purging one item is O(1).
    """

    def __init__(self, location=None):
        self.location = location or default_bin_location()
        self._index_file = os.path.join(self.location, "index.json")
        os.makedirs(self.location, exist_ok=True)
        self._entries = self._load()

    def _load(self):
        try:
            with open(self._index_file, encoding="utf-8") as f:
                raw = json.load(f)
        except (OSError, ValueError):
            return {}
        entries = {}
        for item in raw:
            entry = BinEntry(**item)
            # Skip entries whose files were removed by hand from the bin folder.
            if os.path.exists(self._stored_path(entry)):
                entries[entry.id] = entry
        return entries

    def _save(self):
        tmp = self._index_file + ".tmp"
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump([asdict(e) for e in self._entries.values()], f, indent=2)
        os.replace(tmp, self._index_file)

    def _stored_path(self, entry):
        return os.path.join(self.location, entry.id, entry.name)

    def entries(self):
        """All items in the bin, most recently deleted first."""
        return sorted(self._entries.values(), key=lambda e: e.deleted_at, reverse=True)

    def delete(self, path):
        """Move a file or folder into the bin. Returns its BinEntry."""
        path = os.path.abspath(path)
        if not os.path.exists(path):
            raise FileNotFoundError(f"'{path}' does not exist.")
        entry = BinEntry(
            id=uuid.uuid4().hex,
            name=os.path.basename(path),
            original_path=path,
            deleted_at=time.time(),
            size=path_size(path),
            is_dir=os.path.isdir(path),
        )
        os.makedirs(os.path.join(self.location, entry.id))
        try:
            shutil.move(path, self._stored_path(entry))
        except OSError:
            shutil.rmtree(os.path.join(self.location, entry.id), ignore_errors=True)
            raise
        self._entries[entry.id] = entry
        self._save()
        return entry

    def restore(self, entry_id):
        """Put an item back where it was deleted from. Returns the path it was restored to.

        If something with the same name now exists there, the restored item gets
        a ' (2)' style suffix. If the original folder is gone, it is recreated.
        """
        entry = self._entries[entry_id]
        folder = os.path.dirname(entry.original_path)
        os.makedirs(folder, exist_ok=True)
        target = unique_path(folder, entry.name)
        shutil.move(self._stored_path(entry), target)
        shutil.rmtree(os.path.join(self.location, entry.id), ignore_errors=True)
        del self._entries[entry_id]
        self._save()
        return target

    def purge(self, entry_id):
        """Delete one item from the bin for good."""
        entry = self._entries.pop(entry_id)
        shutil.rmtree(os.path.join(self.location, entry.id), ignore_errors=True)
        self._save()

    def empty(self):
        """Delete everything in the bin for good."""
        for entry_id in list(self._entries):
            shutil.rmtree(os.path.join(self.location, entry_id), ignore_errors=True)
        self._entries.clear()
        self._save()

    def total_size(self):
        return sum(e.size for e in self._entries.values())

    def __len__(self):
        return len(self._entries)

    def __contains__(self, entry_id):
        return entry_id in self._entries
