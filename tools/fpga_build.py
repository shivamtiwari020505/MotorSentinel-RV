"""Prepare or execute isolated Libero runs; never delete an existing project.

Preflight checks file/tool availability, not a license checkout. Libero's own
version check and actual synthesis establish tool/license usability.
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
REFERENCE_COMMIT = "fd0aebb95776a726d3dc6d42c0dd7d0bec89d798"
REFERENCE_TAG = "v2026.04"
REFERENCE_URL = "https://github.com/polarfire-soc/icicle-kit-reference-design.git"
SCRIPTS = {"standalone": "build_motorsentinel.tcl", "icicle-bringup": "build_icicle_bringup.tcl"}


def git(repo: Path, *args: str) -> str:
    return subprocess.check_output(["git", "-C", str(repo), *args], text=True,
                                   stderr=subprocess.PIPE).strip()


def find_libero(explicit: str | None = None) -> Path | None:
    # An explicit path/environment variable must not silently select another tool.
    selected = explicit or os.environ.get("LIBERO")
    if selected:
        resolved = shutil.which(selected) or selected
        path = Path(resolved).expanduser().resolve()
        if not path.is_file():
            raise ValueError(f"Libero executable not found: {path}")
        return path
    found = shutil.which("libero")
    if found:
        return Path(found).resolve()
    if os.name == "nt":
        for base in (Path("C:/Microchip"), Path("C:/Microsemi")):
            if base.is_dir():
                matches = sorted(base.glob("*2025.2*/Designer/bin/libero.exe"))
                if matches:
                    return matches[-1].resolve()
    return None


def check_reference(reference: Path) -> dict:
    actual = git(reference, "rev-parse", "HEAD")
    if actual != REFERENCE_COMMIT:
        raise ValueError(f"reference revision mismatch: {actual}; require {REFERENCE_COMMIT}")
    if git(reference, "diff", "HEAD", "--"):
        raise ValueError("reference checkout has tracked modifications")
    components = reference / "script_support/components"
    expected = {
        "FIC_3_0x4000_0xxx.tcl": '"APBSLOT6ENABLE:false"',
        "PF_CCC_C0.tcl": '"GL3_0_OUT_FREQ:50"',
        "MSS_WRAPPER.tcl": "{ICICLE_MSS:MSS_INT_F2M[58:11]} -value {GND}",
    }
    for name, token in expected.items():
        if token not in (components / name).read_text():
            raise ValueError(f"reference assumption missing: {name}: {token}")
    return {"url": REFERENCE_URL, "tag": REFERENCE_TAG, "commit": actual,
            "apb_slot": 6, "provisional_address": "0x40000600", "clock_hz": 50000000,
            "interrupt": "none: polling-only bring-up"}


def snapshot_sources(root: Path, destination: Path) -> dict[str, str]:
    hashes = {}
    for folder, suffixes in (("rtl", {".sv"}), ("fpga", {".tcl", ".sdc"})):
        for source in sorted((root / folder).rglob("*")):
            if not source.is_file() or source.suffix not in suffixes:
                continue
            relative = source.relative_to(root)
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            data = source.read_bytes()
            target.write_bytes(data)
            hashes[relative.as_posix()] = hashlib.sha256(data).hexdigest()
    return hashes


def write_manifest(run: Path, manifest: dict) -> None:
    (run / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def prepare(root: Path, output: Path, target: str, reference: Path | None,
            executable: Path | None) -> tuple[Path, dict]:
    ref_info = check_reference(reference) if target == "icicle-bringup" and reference else None
    if target == "icicle-bringup" and ref_info is None:
        raise ValueError("icicle-bringup requires --reference pointing to the pinned checkout")
    output.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix=datetime.now(timezone.utc).strftime("%y%m%d-%H%M%S-"), dir=output)).resolve()
    manifest = {
        "schema": 1, "target": target, "status": "preparing",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "source_commit": git(root, "rev-parse", "HEAD"),
        "source_dirty": bool(git(root, "status", "--porcelain")),
        "libero_executable": str(executable) if executable else None,
        "required_libero_version": "2025.2", "license": "not checked",
        "reference": ref_info, "timing": "not measured", "run_directory": str(run),
    }
    write_manifest(run, manifest)
    try:
        manifest["source_sha256"] = snapshot_sources(root, run / "source")
        if ref_info:
            # Upstream creates files in its source tree. A private local clone
            # preserves both the upstream checkout and its Git identity.
            work = run / "ref"
            if os.name == "nt" and len(str(work)) >= 90:
                raise ValueError("upstream requires a path shorter than 90 characters; use --output with a shorter path")
            subprocess.run(["git", "clone", "--no-hardlinks", "--no-checkout",
                            str(reference.resolve()), str(work)], check=True, capture_output=True)
            subprocess.run(["git", "-C", str(work), "checkout", "--detach", REFERENCE_COMMIT],
                           check=True, capture_output=True)
            manifest["reference_work_directory"] = str(work)
        manifest["status"] = "prepared"
    except Exception as error:
        manifest["status"] = "preparation_failed"
        manifest["error"] = str(error)
        raise
    finally:
        write_manifest(run, manifest)
    return run, manifest


def execute(run: Path, manifest: dict, executable: Path) -> int:
    target = manifest["target"]
    script = run / "source/fpga/libero" / SCRIPTS[target]
    env = os.environ.copy()
    env["MSRV_BUILD_DIR"] = str(run)
    if target == "icicle-bringup":
        env["MSRV_REFERENCE_DIR"] = manifest["reference_work_directory"]
    command = [str(executable), f"SCRIPT:{script}", f"LOGFILE:{run / 'libero.log'}"]
    manifest.update(status="running", command=command)
    write_manifest(run, manifest)
    try:
        with (run / "console.log").open("w", encoding="utf-8") as log:
            code = subprocess.run(command, cwd=run, env=env, stdout=log,
                                  stderr=subprocess.STDOUT, check=False).returncode
        # Some tool versions return zero after a script error. Require our Tcl
        # completion marker, written only after all three flow steps.
        logs = "\n".join(path.read_text(encoding="utf-8", errors="replace")
                         for path in (run / "console.log", run / "libero.log") if path.exists())
        complete = code == 0 and "MSRV: build complete;" in logs
        manifest.update(status="flow_completed_review_required" if complete else "failed",
                        exit_code=code, timing="review Libero reports" if complete else "not established",
                        license="flow executed" if complete else "not established")
        return 0 if complete else 1
    except OSError as error:
        manifest.update(status="failed", error=str(error))
        return 1
    finally:
        manifest["finished_utc"] = datetime.now(timezone.utc).isoformat()
        write_manifest(run, manifest)
        from libero_report import summarize
        summarize(run)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--target", choices=SCRIPTS, default="standalone")
    parser.add_argument("--libero", help="executable path, otherwise LIBERO/PATH/default installation")
    parser.add_argument("--reference", type=Path, default=ROOT / "build/vendor/icicle-kit-reference-design")
    parser.add_argument("--output", type=Path, default=ROOT / "build/fpga")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--preflight", action="store_true", help="read-only availability check")
    mode.add_argument("--prepare-only", action="store_true", help="snapshot inputs without running Libero")
    args = parser.parse_args()
    try:
        executable = find_libero(args.libero)
        if args.preflight:
            reference = check_reference(args.reference) if args.target == "icicle-bringup" else None
            print(json.dumps({"libero_executable": str(executable) if executable else None,
                              "required_version": "2025.2", "license": "not checked",
                              "reference": reference}, indent=2))
            return 0 if executable else 2
        if not args.prepare_only and executable is None:
            raise ValueError("Libero not found; set LIBERO/--libero, or use --prepare-only")
        run, manifest = prepare(ROOT, args.output.resolve(), args.target, args.reference, executable)
        print(f"Run directory: {run}", flush=True)
        if args.prepare_only:
            print("Inputs prepared. No synthesis, timing analysis, or license checkout performed.")
            return 0
        return execute(run, manifest, executable)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"FPGA build: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
