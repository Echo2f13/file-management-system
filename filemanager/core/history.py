"""Back / forward navigation, the way a web browser does it, plus a recent-folders list."""

import os

from .datastructures import LRUCache, Stack

RECENT_LIMIT = 10


class NavigationHistory:
    """Two stacks: visiting a new folder pushes the current one onto `back`
    and clears `forward`; going back moves the current folder onto `forward`."""

    def __init__(self, start):
        self.current = start
        self._back = Stack()
        self._forward = Stack()
        self.recent = LRUCache(RECENT_LIMIT)
        self.recent.put(start)

    def visit(self, path):
        if os.path.normcase(path) == os.path.normcase(self.current):
            return
        self._back.push(self.current)
        self._forward.clear()
        self.current = path
        self.recent.put(path)

    def back(self):
        if self._back.is_empty():
            return None
        self._forward.push(self.current)
        self.current = self._back.pop()
        self.recent.put(self.current)
        return self.current

    def forward(self):
        if self._forward.is_empty():
            return None
        self._back.push(self.current)
        self.current = self._forward.pop()
        self.recent.put(self.current)
        return self.current

    def can_go_back(self):
        return not self._back.is_empty()

    def can_go_forward(self):
        return not self._forward.is_empty()

    def recent_folders(self):
        return [p for p in self.recent.keys_recent_first() if os.path.isdir(p)]
