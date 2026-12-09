#!/usr/bin/env python3
"""Install pinned PikaPython sources, restrict music-script capabilities, and generate C."""

import argparse
import json
import subprocess
import sys
from pathlib import Path

import yaml


PROJECT_DIR = Path(__file__).resolve().parent
REPO_ROOT = PROJECT_DIR.parents[1]
PINNED_PIKA_COMMIT = "6adf365da5e806e95cfb90461050099542b97e1a"
PATCH = PROJECT_DIR / "patches" / "pika-v2-instruction-budget.patch"
KERNEL_HEADER = PROJECT_DIR / "pikapython-kernel" / "pika_kernel.h"
CAPABILITY_CONFIG = (
    PROJECT_DIR / ".pikapython" / "source" / "config" /
    "pikapython-capabilities.yaml"
)
AUDIO_PROFILE = "dexter-audio-core"
AUDIO_CORE_ROOTS = {
    "assignment.unpack",
    "binding.constants",
    "binding.container-argument",
    "binding.container-result",
    "builtin.container-construct",
    "builtin.embedded",
    "builtin.len",
    "builtin.print",
    "builtin.scalar-convert",
    "call.defaults",
    "call.keyword",
    "call.reference",
    "container.dict",
    "container.list",
    "container.tuple",
    "exception.basic",
    "flow.pass",
    "iter.builtin",
    "iter.range",
    "library.math",
    "library.random",
    "literal.embedded-int",
    "logic.short-circuit",
    "module.from-import",
    "module.python",
    "object.user-basic",
    "op.augmented",
    "op.bitwise",
    "op.compare-basic",
    "op.membership",
    "op.numeric-basic",
    "op.slice",
    "op.subscript",
    "runtime.frozen-program",
    "runtime.frozen-source",
    "runtime.gc",
    "value.bool",
    "value.float",
    "value.int",
    "value.none",
    "value.string",
}


def run(command: list[str], cwd: Path) -> None:
    subprocess.run(command, cwd=cwd, check=True)


def install_audio_capability_profile() -> None:
    if not CAPABILITY_CONFIG.is_file():
        raise RuntimeError(
            f"PikaPython capability configuration was not found: "
            f"{CAPABILITY_CONFIG}"
        )

    config = yaml.safe_load(CAPABILITY_CONFIG.read_text(encoding="utf-8"))
    profiles = config.get("profiles") if isinstance(config, dict) else None
    full_profile = profiles.get("runtime-full") if isinstance(profiles, dict) else None
    capabilities = config.get("capabilities") if isinstance(config, dict) else None
    full_roots = (
        full_profile.get("roots") if isinstance(full_profile, dict) else None
    )
    if not isinstance(full_roots, list) or not all(
        isinstance(root, str) for root in full_roots
    ):
        raise RuntimeError(
            "The pinned PikaPython source has no valid runtime-full profile."
        )

    missing_roots = AUDIO_CORE_ROOTS.difference(capabilities or {})
    if missing_roots:
        raise RuntimeError(
            "The pinned PikaPython source is missing required audio-core "
            "capabilities: " + ", ".join(sorted(missing_roots))
        )

    audio_profile = dict(full_profile)
    audio_profile["roots"] = sorted(AUDIO_CORE_ROOTS)
    profiles[AUDIO_PROFILE] = audio_profile
    CAPABILITY_CONFIG.write_text(
        yaml.safe_dump(config, allow_unicode=True, sort_keys=False),
        encoding="utf-8",
        newline="\n",
    )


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

    install_audio_capability_profile()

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
