#!/usr/bin/env python3
"""PreBuild entry: delegate to build-operator-catalog.py (JSON single source)."""
from __future__ import annotations

import runpy
from pathlib import Path

if __name__ == "__main__":
    raise SystemExit(runpy.run_path(str(Path(__file__).with_name("build-operator-catalog.py")), run_name="__main__"))
