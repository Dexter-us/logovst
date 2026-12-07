#!/usr/bin/env python3
"""Install pinned PikaPython sources, apply the execution cap, and generate C."""

import argparse
import json
import subprocess
import sys
from pathlib import Path


PROJECT_DIR = Path(__file__).resolve().parent
REPO_ROOT = PROJECT_DIR.parents[1]
PINNED_PIKA_COMMIT = "6adf365da5e806e95cfb90461050099542b97e1a"
PATCH = PROJECT_DIR / "patches" / "pika-v2-instruction-budget.patch"
KERNEL_HEADER = PROJECT_DIR / "pikapython-kernel" / "pika_kernel.h"


def run(command: list[str], cwd: Path) -> None:
    subprocess.run(command, cwd=cwd, check=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--cli",
        required=True,
        type=Path,
        help="Path to PikaPython's pikapython-cli.py",
    )
    args = parser.parse_args()
    cli = args.cli.resolve()
    if not cli.is_file():
        parser.error(f"PikaPython CLI was not found: {cli}")

    run([sys.executable, str(cli), "install"], PROJECT_DIR)

    manifest_path = PROJECT_DIR / ".pikapython" / "install-manifest.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    package = manifest.get("source", {})
    if package.get("commit") != PINNED_PIKA_COMMIT:
        raise RuntimeError(
            "PikaPython source did not match the pinned commit "
            f"{PINNED_PIKA_COMMIT}: {package.get('commit')!r}"
        )

    if not KERNEL_HEADER.is_file():
        raise RuntimeError("PikaPython kernel files were not installed.")
    if "uint64_t instruction_limit;" not in KERNEL_HEADER.read_text(
        encoding="utf-8"
    ):
        run(
            [
                "git",
                "apply",
                "--directory=native/pika-midi-vst3",
                str(PATCH.relative_to(REPO_ROOT)),
            ],
            REPO_ROOT,
        )

    run([sys.executable, str(cli), "build", "--prebuild-only"], PROJECT_DIR)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
