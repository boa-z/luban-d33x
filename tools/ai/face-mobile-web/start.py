#!/usr/bin/env python3
"""Portable SDK-local entrypoint; no installation or device action at startup."""
import os
from pathlib import Path
import subprocess
import sys


def _restart_with_supported_python():
    if sys.version_info >= (3, 10):
        return

    configured = os.environ.get("FR_WEB_PYTHON")
    candidate = Path(configured) if configured else None
    if candidate and candidate.is_file():
        check = subprocess.run(
            [str(candidate), "-c", "import sys; raise SystemExit(sys.version_info < (3, 10))"])
        if check.returncode == 0:
            raise SystemExit(subprocess.call([str(candidate), "-B", __file__, *sys.argv[1:]]))
    raise SystemExit(
        "Python 3.10 or newer is required; set FR_WEB_PYTHON to its executable path")


_restart_with_supported_python()

from bridge import main  # noqa: E402

if __name__ == "__main__":
    main()
