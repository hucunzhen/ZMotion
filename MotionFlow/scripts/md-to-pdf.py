"""Convert MotionFlow markdown to PDF via md-to-pdf (Puppeteer/Chromium)."""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONFIG = Path(__file__).resolve().parent / "md-to-pdf-config.js"
OUT_DIR = ROOT / "docs" / "pdf"


def main() -> None:
    parser = argparse.ArgumentParser(description="Markdown → PDF (Chromium, 中文友好)")
    parser.add_argument(
        "inputs",
        nargs="*",
        type=Path,
        help="md files (default: docs/上位机软件设计.md)",
    )
    parser.add_argument("-o", "--out-dir", type=Path, default=OUT_DIR)
    args = parser.parse_args()
    inputs = args.inputs or [ROOT / "docs" / "上位机软件设计.md"]

    npx = shutil.which("npx")
    if not npx:
        print("npx not found; install Node.js", file=sys.stderr)
        sys.exit(1)

    args.out_dir.mkdir(parents=True, exist_ok=True)

    for md in inputs:
        md = md.resolve()
        if not md.is_file():
            print(f"skip missing: {md}", file=sys.stderr)
            continue
        rc = subprocess.run(
            [
                npx,
                "--yes",
                "md-to-pdf",
                str(md),
                "--config-file",
                str(CONFIG),
            ],
            cwd=str(md.parent),
        ).returncode
        if rc != 0:
            sys.exit(rc)
        generated = md.with_suffix(".pdf")
        target = args.out_dir / generated.name
        if generated.resolve() != target.resolve():
            shutil.copy2(generated, target)
        print(f"Wrote {target}")


if __name__ == "__main__":
    main()