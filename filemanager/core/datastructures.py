"""The data structures the file manager is built on.

Stack         - back / forward navigation history (LIFO).
BoundedStack  - undo history that forgets the oldest action once it is full.
Trie          - prefix tree over file names, for fast "name starts with" search.
DirNode       - n-ary tree mirroring the folder hierarchy, for the tree view and folder sizes.
LRUCache      - recently visited folders, most recent first, with a fixed capacity.

Hash maps (dict) and a min-heap (heapq) are used directly in index.py.
"""

from collections import OrderedDict, deque


class Stack:
    """Last-in, first-out stack. push/pop/peek are O(1)."""

    def __init__(self):
        self._items = []

    def push(self, item):
        self._items.append(item)

    def pop(self):
        if not self._items:
            raise IndexError("pop from empty stack")
        return self._items.pop()

    def peek(self):
        return self._items[-1] if self._items else None

    def clear(self):
        self._items.clear()

    def is_empty(self):
        return not self._items

    def __len__(self):
        return len(self._items)


class BoundedStack:
    """A stack with a maximum size. Pushing onto a full stack drops the oldest item, in O(1)."""

    def __init__(self, capacity):
        self._items = deque(maxlen=capacity)

    def push(self, item):
        self._items.append(item)

    def pop(self):
        if not self._items:
            raise IndexError("pop from empty stack")
        return self._items.pop()

    def peek(self):
        return self._items[-1] if self._items else None

    def clear(self):
        self._items.clear()

    def is_empty(self):
        return not self._items

    def __len__(self):
        return len(self._items)


class TrieNode:
    __slots__ = ("children", "paths")

    def __init__(self):
        self.children = {}
        # Full paths of every file whose name ends at this node.
        self.paths = []


class Trie:
    """Prefix tree keyed on lower-cased file names.

    insert is O(L) and starts_with is O(P + K), where L is the name length,
    P the prefix length and K the number of matches.
    """

    def __init__(self):
        self.root = TrieNode()
        self.size = 0

    def insert(self, name, path):
        node = self.root
        for ch in name.lower():
            node = node.children.setdefault(ch, TrieNode())
        node.paths.append(path)
        self.size += 1

    def starts_with(self, prefix):
        """All paths whose file name starts with `prefix` (case-insensitive)."""
        node = self.root
        for ch in prefix.lower():
            node = node.children.get(ch)
            if node is None:
                return []
        results = []
        stack = [node]
        while stack:  # iterative DFS, so deep tries cannot hit the recursion limit
            current = stack.pop()
            results.extend(current.paths)
            stack.extend(current.children.values())
        return results


class DirNode:
    """A node in the folder tree: a folder with child folders and files, or a single file."""

    __slots__ = ("name", "path", "is_dir", "size", "children", "parent")

    def __init__(self, name, path, is_dir, size=0, parent=None):
        self.name = name
        self.path = path
        self.is_dir = is_dir
        self.size = size  # for a folder, filled in by compute_sizes()
        self.children = []
        self.parent = parent

    def add_child(self, child):
        child.parent = self
        self.children.append(child)
        return child

    def compute_sizes(self):
        """Set every folder's size to the total of everything inside it (post-order traversal).

        Iterative, so very deep folder trees are fine. Returns the root's total size.
        """
        order = []
        stack = [self]
        while stack:
            node = stack.pop()
            order.append(node)
            stack.extend(child for child in node.children if child.is_dir)
        # Children always come after their parent in `order`, so walking it
        # backwards totals each folder after all of its sub-folders.
        for node in reversed(order):
            node.size = sum(child.size for child in node.children)
        return self.size

    def count(self):
        """(number of folders, number of files) below this node, not counting itself."""
        folders = files = 0
        stack = list(self.children)
        while stack:
            node = stack.pop()
            if node.is_dir:
                folders += 1
                stack.extend(node.children)
            else:
                files += 1
        return folders, files

    def sorted_children(self):
        """Folders first, then files, each alphabetically."""
        return sorted(self.children, key=lambda n: (not n.is_dir, n.name.lower()))


class LRUCache:
    """Keeps the most recently used keys, up to `capacity`. get/put are O(1)."""

    def __init__(self, capacity):
        self.capacity = capacity
        self._data = OrderedDict()

    def put(self, key, value=None):
        if key in self._data:
            self._data.move_to_end(key)
        self._data[key] = value
        if len(self._data) > self.capacity:
            self._data.popitem(last=False)

    def get(self, key, default=None):
        if key not in self._data:
            return default
        self._data.move_to_end(key)
        return self._data[key]

    def remove(self, key):
        self._data.pop(key, None)

    def keys_recent_first(self):
        return list(reversed(self._data.keys()))

    def __contains__(self, key):
        return key in self._data

    def __len__(self):
        return len(self._data)
