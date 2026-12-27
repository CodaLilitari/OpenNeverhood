"""Optional setup progress between complete resources. No files in standalone use."""
import os
from pathlib import Path
import time

_last = 0.


def checkpoint(index, total):
    global _last
    path = os.environ.get("ONH_WORKSHOP_PROGRESS")
    if not path:
        return
    cancel = os.environ.get("ONH_WORKSHOP_CANCEL")
    if cancel and Path(cancel).is_file():
        raise SystemExit(130)
    now = time.monotonic()
    if index in (1, total) or now - _last > .75:
        _last = now
        try:
            Path(path).write_text(f"{index} {total}", encoding="ascii")
        except OSError:
            pass  # A status update should never interrupt the actual export.
