"""Board-free tests of build isolation and failure reporting, not FPGA timing."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import fpga_build as build
import libero_report


class BuildRunnerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="msrv build tests ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def test_runs_are_distinct_and_snapshot_is_immutable(self):
        for directory in ("rtl", "fpga/libero"):
            (self.root / directory).mkdir(parents=True)
        source = self.root / "rtl/example.sv"
        source.write_bytes(b"original\n")
        with patch.object(build, "git", return_value="revision"):
            first, manifest = build.prepare(self.root, self.root / "runs", "standalone", None, None)
            second, _ = build.prepare(self.root, self.root / "runs", "standalone", None, None)
        self.assertNotEqual(first, second)
        source.write_bytes(b"changed\n")
        self.assertEqual((first / "source/rtl/example.sv").read_bytes(), b"original\n")
        self.assertEqual(manifest["source_sha256"]["rtl/example.sv"], hashlib.sha256(b"original\n").hexdigest())
        self.assertEqual(manifest["status"], "prepared")
        self.assertEqual(manifest["license"], "not checked")

    def test_wrong_reference_is_rejected_before_output(self):
        with patch.object(build, "git", return_value="wrong"):
            with self.assertRaisesRegex(ValueError, "revision mismatch"):
                build.prepare(self.root, self.root / "runs", "icicle-bringup", self.root, None)
        self.assertFalse((self.root / "runs").exists())

    def test_dirty_reference_is_rejected(self):
        with patch.object(build, "git", side_effect=[build.REFERENCE_COMMIT, "diff"]):
            with self.assertRaisesRegex(ValueError, "tracked modifications"):
                build.check_reference(self.root)

    def test_explicit_missing_tool_does_not_fall_back(self):
        with self.assertRaisesRegex(ValueError, "executable not found"):
            build.find_libero(str(self.root / "missing.exe"))

    def run_fake_tool(self, code, output):
        manifest = {"target": "standalone", "status": "prepared"}
        def fake_run(command, **kwargs):
            self.assertEqual(len(command), 3)  # Paths with spaces remain single arguments.
            self.assertTrue(command[1].startswith("SCRIPT:"))
            self.assertEqual(kwargs["env"]["MSRV_BUILD_DIR"], str(self.root))
            kwargs["stdout"].write(output)
            return subprocess.CompletedProcess(command, code)
        with patch.object(build.subprocess, "run", side_effect=fake_run):
            with contextlib.redirect_stdout(io.StringIO()):
                result = build.execute(self.root, manifest, self.root / "fake libero.exe")
        return result, json.loads((self.root / "manifest.json").read_text())

    def test_zero_exit_without_completion_is_failure(self):
        result, manifest = self.run_fake_tool(0, "ERROR: license unavailable\n")
        self.assertEqual(result, 1)
        self.assertEqual(manifest["status"], "failed")
        self.assertIn("license unavailable", (self.root / "summary.md").read_text())

    def test_nonzero_exit_is_failure_even_with_marker(self):
        result, manifest = self.run_fake_tool(3, "MSRV: build complete; test fixture\n")
        self.assertEqual(result, 1)
        self.assertEqual(manifest["exit_code"], 3)

    def test_completed_flow_still_requires_timing_review(self):
        result, manifest = self.run_fake_tool(0, "MSRV: build complete; test fixture\n")
        self.assertEqual(result, 0)
        self.assertEqual(manifest["status"], "flow_completed_review_required")
        summary = (self.root / "summary.md").read_text()
        self.assertIn("No timing report found", summary)
        self.assertIn("not a timing-closure", summary)

    def test_launch_failure_is_recorded(self):
        with patch.object(build.subprocess, "run", side_effect=OSError("launch denied")):
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(build.execute(self.root, {"target": "standalone"}, Path("missing")), 1)
        self.assertEqual(json.loads((self.root / "manifest.json").read_text())["status"], "failed")

    def test_bringup_report_finds_reference_project(self):
        build.write_manifest(self.root, {"target": "icicle-bringup", "status": "failed"})
        reports = self.root / "ref/BASE_DESIGN_FD0AEBB9/designer/BASE_DESIGN_FD0AEBB95776A726D3"
        reports.mkdir(parents=True)
        (reports / "top_layout_log.log").write_text("4LUT: 123\n")
        (reports / "top_timing.rpt").write_text("Worst slack: -1.0 ns\n")
        with contextlib.redirect_stdout(io.StringIO()):
            summary = libero_report.summarize(self.root).read_text()
        self.assertIn("4LUT: 123", summary)
        self.assertIn("Worst slack: -1.0 ns", summary)
        self.assertIn("**failed**", summary)


@unittest.skipUnless(shutil.which("tclsh"), "Tcl required for script execution tests")
class StandaloneTclTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="msrv tcl tests ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        build.snapshot_sources(ROOT, self.root / "source")
        self.script = self.root / "source/fpga/libero/build_motorsentinel.tcl"
        self.harness = self.root / "harness.tcl"
        self.harness.write_text('''
proc get_libero_version {} { return $::env(TEST_VERSION) }
proc new_project {args} { puts "CREATED" }
proc project_settings {args} {}
proc create_links {args} { puts "LINK $args" }
proc build_design_hierarchy {args} {}
proc set_root {args} {}
proc organize_tool_files {args} {}
proc save_project {args} {}
proc run_tool {args} {
    puts "TOOL $args"
    if {$::env(TEST_FAIL) eq [lindex $args 1]} { error "injected tool failure" }
}
source [lindex $argv 0]
''')

    def run_tcl(self, version="2025.2.0", failure=""):
        env = dict(os.environ, MSRV_BUILD_DIR=(self.root / "output").as_posix(),
                   TEST_VERSION=version, TEST_FAIL=failure)
        return subprocess.run([shutil.which("tclsh"), self.harness.as_posix(), self.script.as_posix()],
                              env=env, capture_output=True, text=True, timeout=15)

    def test_real_tcl_sources_and_step_order(self):
        result = self.run_tcl()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count("LINK "), 14)  # 13 RTL + SDC
        self.assertLess(result.stdout.index("TOOL -name SYNTHESIZE"), result.stdout.index("TOOL -name PLACEROUTE"))
        self.assertIn("MSRV: build complete;", result.stdout)

    def test_existing_project_is_preserved(self):
        project = self.root / "output/motorsentinel"
        project.mkdir(parents=True)
        sentinel = project / "keep.txt"
        sentinel.write_text("preserve me")
        result = self.run_tcl()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("project already exists", result.stderr)
        self.assertEqual(sentinel.read_text(), "preserve me")
        self.assertNotIn("CREATED", result.stdout)

    def test_missing_rtl_or_constraints_fails_before_creation(self):
        for relative in ("rtl/edgematrix_pe.sv", "fpga/constraints/motorsentinel_top.sdc"):
            path = self.root / "source" / relative
            data = path.read_bytes()
            path.unlink()
            result = self.run_tcl()
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("missing", result.stderr)
            self.assertNotIn("CREATED", result.stdout)
            path.write_bytes(data)

    def test_wrong_libero_version_fails_before_creation(self):
        result = self.run_tcl(version="2026.1")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Libero SoC 2025.2 required", result.stderr)
        self.assertNotIn("CREATED", result.stdout)

    def test_synthesis_failure_stops_later_steps(self):
        result = self.run_tcl(failure="SYNTHESIZE")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("FAILED during synthesis", result.stdout)
        self.assertNotIn("TOOL -name PLACEROUTE", result.stdout)
        self.assertNotIn("MSRV: build complete;", result.stdout)


@unittest.skipUnless(shutil.which("tclsh"), "Tcl required for script execution tests")
class BringupTclTests(unittest.TestCase):
    """Execute our overlay Tcl with the upstream generation/tool boundary stubbed.

    These verify sequencing and guards, not Libero APIs, DRC or synthesis.
    The real pinned upstream checkout is independently checked by preparation.
    """
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="msrv bringup tcl ")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        build.snapshot_sources(ROOT, self.root / "source")
        (self.root / "ref").mkdir()
        self.script = self.root / "source/fpga/libero/build_icicle_bringup.tcl"
        self.harness = self.root / "harness.tcl"
        self.harness.write_text('''
proc get_libero_version {} { return $::env(TEST_VERSION) }
rename exec real_exec
proc exec {args} { return $::env(TEST_REVISION) }
rename source real_source
proc source {path} {
    if {$path eq "MPFS_ICICLE_KIT_REFERENCE_DESIGN.tcl"} {
        if {$::argv ne "MPFS250T MSS_LINUX"} { error "wrong upstream options" }
        set ::top_level_name BASE_DESIGN_FD0AEBB95776A726D3
        puts BASE_CREATED
    } else { uplevel 1 [list real_source $path] }
}
foreach command {project_settings configure_core generate_component
    sd_update_instance sd_connect_pin_to_port save_smartdesign create_links
    build_design_hierarchy create_hdl_core hdl_core_add_bif sd_instantiate_hdl_core
    sd_connect_pins smartdesign derive_constraints_sdc save_project run_tool} {
    proc $command {args} [format {
        puts [list %s {*}$args]
        if {$::env(TEST_FAIL) eq "%s"} { error "injected failure" }
    } $command $command]
}
real_source [lindex $argv 0]
''')

    def run_tcl(self, revision=build.REFERENCE_COMMIT, version="2025.2", failure=""):
        env = dict(os.environ, MSRV_REFERENCE_DIR=(self.root / "ref").as_posix(),
                   TEST_VERSION=version, TEST_REVISION=revision, TEST_FAIL=failure)
        return subprocess.run([shutil.which("tclsh"), self.harness.as_posix(), self.script.as_posix()],
                              env=env, capture_output=True, text=True, timeout=15)

    def test_overlay_connects_slot_clock_reset_and_enables_strict_drc(self):
        result = self.run_tcl()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("APBSLOT6ENABLE:true", result.stdout)
        self.assertIn("FIC_3_ADDRESS_GENERATION_1:MSRV_APB MSRV_BRINGUP:APBslave", result.stdout)
        self.assertIn("PCLK MSRV_BRINGUP:PCLK", result.stdout)
        self.assertIn("PRESETN MSRV_BRINGUP:PRESETn", result.stdout)
        self.assertIn("-memory_map_drc_change_error_to_warning 0", result.stdout)
        self.assertLess(result.stdout.index("smartdesign -memory_map"), result.stdout.index("run_tool -name SYNTHESIZE"))
        self.assertIn("MSRV: build complete;", result.stdout)
        self.assertNotIn("PROGRAMDEVICE", result.stdout)

    def test_wrong_reference_stops_before_upstream(self):
        result = self.run_tcl(revision="wrong")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("reference revision mismatch", result.stderr)
        self.assertNotIn("BASE_CREATED", result.stdout)

    def test_wrong_version_stops_before_upstream(self):
        result = self.run_tcl(version="2026.1")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("2025.2 is required", result.stderr)
        self.assertNotIn("BASE_CREATED", result.stdout)

    def test_existing_reference_project_is_rejected(self):
        project = self.root / "ref/BASE_DESIGN_FD0AEBB9"
        project.mkdir()
        result = self.run_tcl()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("already exists", result.stderr)
        self.assertTrue(project.exists())
        self.assertNotIn("BASE_CREATED", result.stdout)

    def test_component_generation_failure_stops_flow(self):
        result = self.run_tcl(failure="generate_component")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("injected failure", result.stderr)
        self.assertNotIn("run_tool", result.stdout)
        self.assertNotIn("MSRV: build complete;", result.stdout)


if __name__ == "__main__":
    unittest.main()
