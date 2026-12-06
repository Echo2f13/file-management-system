"""Run slow work (scanning, copying big folders) off the GUI thread so the window never freezes."""

from PySide6.QtCore import QObject, QThread, Signal


class _Runner(QObject):
    finished = Signal(object)  # the function's return value
    failed = Signal(str)
    progress = Signal(int, str)

    def __init__(self, fn):
        super().__init__()
        self._fn = fn

    def run(self):
        try:
            result = self._fn(self)
        except Exception as e:  # report anything to the GUI rather than kill the thread silently
            self.failed.emit(str(e))
        else:
            self.finished.emit(result)


class Task(QObject):
    """Runs `fn(task)` in a background thread.

    Inside fn, call task.report(count, text) to send progress and check
    task.is_cancelled() to stop early. Connect to `finished`, `failed`, `progress`.
    """

    finished = Signal(object)
    failed = Signal(str)
    progress = Signal(int, str)

    def __init__(self, fn, parent=None):
        super().__init__(parent)
        self._thread = QThread()
        self._runner = _Runner(lambda runner: fn(self))
        self._runner.moveToThread(self._thread)
        self._thread.started.connect(self._runner.run)
        self._runner.finished.connect(self._on_finished)
        self._runner.failed.connect(self._on_failed)
        self._runner.progress.connect(self.progress)
        self._runner.finished.connect(self._thread.quit)
        self._runner.failed.connect(self._thread.quit)
        self._thread.finished.connect(self._cleanup)
        self._cancelled = False
        self._running = False  # the work itself is in progress
        self._thread_alive = False  # the thread has not shut down yet (outlives the work briefly)

    def _on_finished(self, result):
        # Clear the flag before telling listeners, so their handlers see the task as done.
        self._running = False
        self.finished.emit(result)

    def _on_failed(self, message):
        self._running = False
        self.failed.emit(message)

    def start(self):
        self._running = True
        self._thread_alive = True
        self._thread.start()

    def report(self, count, text=""):
        self._runner.progress.emit(count, text)

    def cancel(self):
        self._cancelled = True

    def is_cancelled(self):
        return self._cancelled

    def is_running(self):
        return self._running

    def wait(self):
        if self._thread_alive:  # once shut down, the thread object is already deleted
            self._thread.wait()

    def _cleanup(self):
        self._running = False
        self._thread_alive = False
        self._runner.deleteLater()
        self._thread.deleteLater()
