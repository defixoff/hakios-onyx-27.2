#!/usr/bin/env python3
"""Unit tests for tools/onyx_d27_report.py."""

from __future__ import annotations

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import onyx_d27_report as report  # noqa: E402


VALID_LOG = """\
cmdline: debug=0x8 cpus=7 thermal=2 metal=1 metal_m2v=1 loader_return_after=120
MiniIOMobileFramebuffer: flipping: 3 frames of 14336 KB at 0xfc800000 0xfd600000 0xfe400000
thermal: hottest sensor 58.4 C
wifi: THE RADIO IS UP, 1.5 s after the kernel began on it
HakiosMetal[backboardd 34]: device: Adreno (TM) 825 (raytracing disabled) (metal2vulkan over Turnip, class NativeBridgeMetalDevice)
[  730.958571]: MiniIOMobileFramebuffer: swap 5 (#4): surfaces 1 0 0 0
--- loader_return_after expired ---
== END OF LOG ==
"""


VALID_P0_LOG = """\
== XNULOADER run (usb) ==
cmdline: debug=0x8 bootcpu=1 cpus=7 thermal=2 fb_hz=60 metal=1 metal_m2v=1 loader_return_after=180
== KERNEL LOG ==
thermal: onyx: trip 70.0 C, clear 62.0 C, critical 95.0 C; the groups at rows 14 20 22 22
onyx-touch: live THP 18x39 tracking active (seq=0x2, hdr-fast=1)
MiniIOMobileFramebuffer: flipping: 3 frames of 14336 KB at 0xfc800000 0xfd600000 0xfe400000
tl: h at 100000000 hottest 650 sensor 2
thermal: 65.0 C: held back 0 of 17 (rows 14 20 22 22)
wifi: THE RADIO IS UP, 1.5 s after the kernel began on it
HakiosMetal[backboardd 34]: device: Adreno (TM) 825 (raytracing disabled) (metal2vulkan over Turnip, class NativeBridgeMetalDevice)
[  150.000000]: MiniIOMobileFramebuffer: swap 5 (#4): surfaces 1 0 0 0
MiniIOMobileFramebuffer: flipping: 120 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns
buttons: so far 2 presses of power, 0 of volume up, 0 of volume down
tl: h at 279500000 hottest 720 sensor 2
--- loader_return_after expired ---
adreno: 0: GMU accepted slumber
--- kernel message buffer ---
lx: the network is NOT joined, 0 s after it was joined
== END OF LOG ==
"""


class OnyxD27ReportTests(unittest.TestCase):
    def test_valid_log_passes_strict(self) -> None:
        rec = report.parse_log_lines(VALID_LOG.splitlines(), "valid.log")
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["timer_sec"], 120)
        self.assertTrue(rec["expired"])
        self.assertTrue(rec["end_marker"])
        self.assertFalse(rec["live_snapshot"])
        self.assertFalse(rec["panic"])
        self.assertEqual(rec["springboard_crashes"], [])
        self.assertEqual(rec["backboardd_crashes"], [])
        self.assertEqual(rec["ui_signal_exits"], [])
        self.assertFalse(rec["nil_url"])
        self.assertIsNone(rec["ramfs_failures_min"])
        self.assertEqual(rec["ramfs_events"], {})
        self.assertFalse(rec["sqlite_full"])
        self.assertFalse(rec["m2v_denied"])
        self.assertTrue(rec["adreno825_backboardd"])
        self.assertEqual(rec["thermal_sample"], 58.4)
        self.assertEqual(rec["flip_buffers"], 3)
        self.assertTrue(rec["swap5"])
        self.assertTrue(rec["wifi_radio"])

    def test_duplicate_crash_lines_deduplicated(self) -> None:
        log = VALID_LOG + (
            "hakios: crash SpringBoard[30] signal 6 pc 259cac1fc lr 19d5fa440 sp 16fd73750 far 0\n"
            "hakios: crash SpringBoard[30] signal 6 pc 259cac1fc lr 19d5fa440 sp 16fd73750 far 0\n"
            "hakios: crash backboardd[34] signal 11 pc 1111 lr 2222 sp 3333 far 0\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "dup.log")
        self.assertEqual(len(rec["springboard_crashes"]), 1)
        self.assertEqual(len(rec["backboardd_crashes"]), 1)
        self.assertFalse(rec["strict_ok"])
        self.assertIn("springboard_crashes=1", rec["strict_failures"])
        self.assertIn("backboardd_crashes=1", rec["strict_failures"])

    def test_panic_with_timer_and_ramfs_max_not_sum(self) -> None:
        log = VALID_LOG + (
            "[ 10.0]: ramfs: page allocation failed (1 total): inode 1, offset 0, spare 0, pages 10/100\n"
            "[ 11.0]: ramfs: page allocation failed (2 total): inode 1, offset 0, spare 0, pages 10/100\n"
            "[ 12.0]: ramfs: page allocation failed (4 total): inode 1, offset 0, spare 0, pages 10/100\n"
            "ramfs: alloc kind=primary wait=0 kr=3 count=1\n"
            "ramfs: alloc kind=primary wait=0 kr=3 count=4\n"
            "ramfs: alloc kind=shared-ok wait=0 kr=0 count=2\n"
            "ramfs: alloc kind=shared-fail wait=0 kr=3 count=1\n"
            "panic(cpu 3 caller 0xfffffff007d23ccc): vm_kern.c:870 Assertion failed\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "panic.log")
        self.assertTrue(rec["panic"])
        self.assertEqual(rec["timer_sec"], 120)
        self.assertEqual(rec["ramfs_failures_min"], 4)
        self.assertEqual(
            rec["ramfs_events"], {"primary": 4, "shared-ok": 2, "shared-fail": 1}
        )
        self.assertTrue(any("primary" in w for w in rec["warnings"]))
        self.assertFalse(rec["strict_ok"])
        self.assertIn("panic", rec["strict_failures"])
        self.assertIn("ramfs_event:shared-fail=1", rec["strict_failures"])

    def test_shared_ok_with_primary_warns_but_passes_strict(self) -> None:
        log = VALID_LOG + (
            "ramfs: alloc kind=primary wait=0 kr=3 count=1\n"
            "ramfs: alloc kind=shared-ok wait=0 kr=0 count=1\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "shared_ok.log")
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(len(rec["warnings"]), 1)

    def test_incomplete_log_fails_strict(self) -> None:
        log = "cmdline: debug=0x8 cpus=7\n"
        rec = report.parse_log_lines(log.splitlines(), "incomplete.log")
        self.assertFalse(rec["strict_ok"])
        self.assertIsNone(rec["timer_sec"])
        self.assertFalse(rec["expired"])
        self.assertFalse(rec["end_marker"])
        self.assertFalse(rec["live_snapshot"])
        self.assertEqual(rec["ui_signal_exits"], [])
        self.assertIsNone(rec["thermal_sample"])
        self.assertFalse(rec["swap5"])
        self.assertIn("missing_timer_sec", rec["strict_failures"])
        self.assertIn("not_expired", rec["strict_failures"])
        self.assertIn("missing_end_marker", rec["strict_failures"])
        self.assertNotIn("live_snapshot", rec["strict_failures"])

    def test_ui_signal_exits_timestamp_dedup_and_distinct_keys(self) -> None:
        log = VALID_LOG + (
            "[  410.123456]: exec: backboardd[34] ends by signal 15 from 0xfffffff007d23ccc\n"
            "--- kept lines ---\n"
            "[  410.123456]: exec: backboardd[34] ends by signal 15 from 0xfffffff007d23ccc\n"
            "exec: backboardd[34] ends by signal 9 from 0xfffffff007d23ddd\n"
            "[  415.000000]: exec: SpringBoard[34] ends by signal 15 from 0xfffffff007d23eee\n"
            "[  416.000000]: exec: replicatord[42] ends by signal 9 from 0xfffffff007d23fff\n"
            "[  417.000000]: runningboardd[29]: SIGKILL to SpringBoard[30]\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "ui_exits.log")
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(rec["springboard_crashes"], [])
        self.assertEqual(rec["backboardd_crashes"], [])
        self.assertEqual(
            rec["ui_signal_exits"],
            [
                {"process": "backboardd", "pid": 34, "signal": 15},
                {"process": "backboardd", "pid": 34, "signal": 9},
                {"process": "SpringBoard", "pid": 34, "signal": 15},
            ],
        )
        self.assertIn("ui_signal_exits=3", rec["strict_failures"])
        self.assertFalse(rec["live_snapshot"])
        text = report.format_text(rec)
        self.assertIn("live_snapshot=False", text)
        self.assertIn("backboardd=2 SpringBoard=1", text)
        self.assertIn("backboardd[34]/15", text)
        self.assertIn("backboardd[34]/9", text)
        self.assertIn("SpringBoard[34]/15", text)

    def test_live_snapshot_with_completion_markers_fails_strict(self) -> None:
        log = "== KERNEL LOG (the kernel is still running) ==\n" + VALID_LOG
        rec = report.parse_log_lines(log.splitlines(), "live.log")
        self.assertTrue(rec["live_snapshot"])
        self.assertTrue(rec["expired"])
        self.assertTrue(rec["end_marker"])
        self.assertEqual(rec["ui_signal_exits"], [])
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(rec["strict_failures"], ["live_snapshot"])
        text = report.format_text(rec)
        self.assertIn("live_snapshot=True", text)
        self.assertIn("ui_signal_exits: backboardd=0 SpringBoard=0", text)

    def test_cli_two_files_isolation_json_and_text(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "live_exit.log"
            p2 = Path(td) / "clean.log"
            p1.write_text(
                "== KERNEL LOG (the kernel is still running) ==\n"
                + VALID_LOG
                + "[  100.0]: exec: backboardd[96] ends by signal 15 from 0xffff\n",
                encoding="utf-8",
            )
            p2.write_text(VALID_LOG, encoding="utf-8")

            buf_json = io.StringIO()
            with redirect_stdout(buf_json):
                rc = report.main(["--json", "--strict", str(p1), str(p2)])
            self.assertEqual(rc, 1)
            data = json.loads(buf_json.getvalue())
            self.assertEqual(len(data), 2)
            self.assertTrue(data[0]["live_snapshot"])
            self.assertEqual(
                data[0]["ui_signal_exits"],
                [{"process": "backboardd", "pid": 96, "signal": 15}],
            )
            self.assertFalse(data[0]["strict_ok"])
            self.assertIn("ui_signal_exits=1", data[0]["strict_failures"])
            self.assertIn("live_snapshot", data[0]["strict_failures"])

            self.assertFalse(data[1]["live_snapshot"])
            self.assertEqual(data[1]["ui_signal_exits"], [])
            self.assertTrue(data[1]["strict_ok"])

            buf_text = io.StringIO()
            with redirect_stdout(buf_text):
                rc_text = report.main([str(p1), str(p2)])
            self.assertEqual(rc_text, 0)
            out_text = buf_text.getvalue()
            self.assertIn("live_snapshot=True", out_text)
            self.assertIn("backboardd[96]/15", out_text)
            self.assertIn("live_snapshot=False", out_text)

    def test_cli_two_files_json_and_strict(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "ok.log"
            p2 = Path(td) / "bad.log"
            p1.write_text(VALID_LOG, encoding="utf-8")
            p2.write_text(
                VALID_LOG
                + "*** Terminating app due to uncaught exception 'NSInvalidArgumentException', reason: '*** -[NSURL initFileURLWithPath:]: nil string parameter'\n"
                + "NSSQLiteErrorDomain = 13;\n"
                + "HakiosMetal[iconservicesagent 69]: no metal2vulkan device (PermissionDenied)\n",
                encoding="utf-8",
            )
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = report.main(["--json", "--strict", str(p1), str(p2)])
            self.assertEqual(rc, 1)
            data = json.loads(buf.getvalue())
            self.assertEqual(len(data), 2)
            self.assertTrue(data[0]["strict_ok"])
            self.assertFalse(data[1]["strict_ok"])
            self.assertTrue(data[1]["nil_url"])
            self.assertTrue(data[1]["sqlite_full"])
            self.assertTrue(data[1]["m2v_denied"])

    def test_service_crashes_dedup_aliases_glued_and_sigkill(self) -> None:
        log = VALID_LOG + (
            "hakios: crash iconservicesagen[68] signal 6 pc 1 lr 2 sp 3 far 0\n"
            "exec: iconservicesagent[68] ends by signal 6 from 0xffff\n"
            "userabort: iconservicesagent[68] aborts, shared cache slide 0x1\n"
            "--- kept lines ---\n"
            "hakios: crash iconservicesagen[68] signal 6 pc 1 lr 2 sp 3 far 0\n"
            "hakios: crash WidgetRenderer_D[220] signal 11 pc 4 lr 5 sp 6 far 0\n"
            "rtrequest_common_locked: 224.0.0.251->link#0->lo0userabort: safetyalertsd[302] aborts, slide 0x1\n"
            "exec: WidgetRenderer_Default[99] ends by signal 9 from 0xffff\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "svc.log")
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(len(rec["service_crashes"]), 3)
        self.assertIn("service_crashes=3", rec["strict_failures"])
        by_key = {
            (c["process"], c["pid"], c["signal"]): c["sources"]
            for c in rec["service_crashes"]
        }
        self.assertEqual(
            by_key[("iconservicesagent", 68, 6)], ["exec", "hakios", "userabort"]
        )
        self.assertEqual(by_key[("WidgetRenderer_Default", 220, 11)], ["hakios"])
        self.assertEqual(by_key[("safetyalertsd", 302, 6)], ["userabort"])
        self.assertEqual(
            rec["service_sigkills"],
            [{"process": "WidgetRenderer_Default", "pid": 99, "signal": 9}],
        )

    def test_single_sigkill_extension_does_not_fail_strict_or_p0(self) -> None:
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            "exec: WidgetRenderer_Default[99] ends by signal 9 from 0xffff\n"
            "--- loader_return_after expired ---",
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "sk.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(len(rec["service_sigkills"]), 1)

    def test_ui_orphan_userabort_and_gpu_reject_and_nul(self) -> None:
        log = VALID_LOG + (
            "user\x00abort: SpringBoard[44] aborts, shared cache slide 0x1\n"
            "HakiosGPU: a submission of 135 command buffers in 671 buffers: not taken\n"
            "HakiosGPU: a submission of 135 command buffers in 671 buffers: not taken\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "orphan.log")
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(
            rec["ui_orphan_useraborts"],
            [{"process": "SpringBoard", "pid": 44, "signal": 6}],
        )
        self.assertIn("ui_useraborts=1", rec["strict_failures"])
        self.assertEqual(
            rec["gpu_submit_rejections"],
            [{"command_buffers": 135, "buffers": 671}],
        )
        self.assertIn("gpu_submit_rejected", rec["strict_failures"])

    def test_p0_clean_profile_and_old_valid_log_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p_p0 = Path(td) / "p0_clean.log"
            p_old = Path(td) / "old_valid.log"
            p_p0.write_text(VALID_P0_LOG, encoding="utf-8")
            p_old.write_text(VALID_LOG, encoding="utf-8")

            buf = io.StringIO()
            with redirect_stdout(buf):
                rc_clean = report.main(["--json", "--p0", str(p_p0)])
            self.assertEqual(rc_clean, 0, buf.getvalue())
            clean_rec = json.loads(buf.getvalue())[0]
            self.assertTrue(clean_rec["strict_ok"], clean_rec["strict_failures"])
            self.assertEqual(clean_rec["tl_duration_us"], 179_500_000)
            self.assertEqual(clean_rec["tl_peak_tenths"], 720)
            self.assertEqual(clean_rec["power_presses_max"], 2)
            self.assertIs(clean_rec["wifi_joined"], False)

            buf2 = io.StringIO()
            with redirect_stdout(buf2):
                rc_old = report.main(["--json", "--p0", str(p_old)])
            self.assertEqual(rc_old, 1)
            old_rec = json.loads(buf2.getvalue())[0]
            self.assertFalse(old_rec["strict_ok"])
            self.assertIn("timer_sec_lt_180=120", old_rec["strict_failures"])

    def test_p0_rejects_wrong_marker_order_and_post_expired_tl_padding(self) -> None:
        bad_order = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---\nadreno: 0: GMU accepted slumber\n--- kernel message buffer ---",
            "--- kernel message buffer ---\nadreno: 0: GMU accepted slumber\n--- loader_return_after expired ---",
        )
        rec_order = report.apply_p0_checks(
            report.parse_log_lines(bad_order.splitlines(), "order.log")
        )
        self.assertFalse(rec_order["strict_ok"])
        self.assertIn("invalid_marker_order", rec_order["strict_failures"])

        padded_tl = VALID_P0_LOG.replace(
            "tl: h at 279500000 hottest 720 sensor 2\n--- loader_return_after expired ---",
            "tl: h at 120000000 hottest 720 sensor 2\n--- loader_return_after expired ---\ntl: h at 290000000 hottest 720 sensor 2",
        )
        rec_pad = report.apply_p0_checks(
            report.parse_log_lines(padded_tl.splitlines(), "pad.log")
        )
        self.assertFalse(rec_pad["strict_ok"])
        self.assertEqual(rec_pad["tl_duration_us"], 20_000_000)
        self.assertTrue(
            any(f.startswith("tl_duration_short=") for f in rec_pad["strict_failures"])
        )

    def test_same_pid_in_two_files_isolated(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "a.log"
            p2 = Path(td) / "b.log"
            line = "exec: safetyalertsd[205] ends by signal 6 from 0xffff\n"
            p1.write_text(VALID_LOG + line, encoding="utf-8")
            p2.write_text(VALID_LOG + line, encoding="utf-8")
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = report.main(["--json", "--strict", str(p1), str(p2)])
            self.assertEqual(rc, 1)
            data = json.loads(buf.getvalue())
            self.assertEqual(len(data[0]["service_crashes"]), 1)
            self.assertEqual(len(data[1]["service_crashes"]), 1)

    def test_p0_redacts_sensitive_cmdline_tokens_in_json(self) -> None:
        log = VALID_P0_LOG.replace(
            "loader_return_after=180",
            "identity=DEADBEEF1234 wifi_mac=aa:bb:cc:dd:ee:ff loader_return_after=180",
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "sens.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        dumped = json.dumps(rec)
        self.assertNotIn("DEADBEEF1234", dumped)
        self.assertNotIn("aa:bb:cc:dd:ee:ff", dumped)
        self.assertNotIn("identity=", dumped)
        self.assertNotIn("wifi_mac=", dumped)
        self.assertEqual(
            rec["cmdline_tokens"],
            sorted((*report.P0_REQUIRED_CMDLINE_TOKENS, "fb_hz=60")),
        )

    def test_p0_rejects_second_run_on_same_line(self) -> None:
        log = VALID_P0_LOG.replace(
            "== XNULOADER run (usb) ==",
            "== XNULOADER run (usb) == == XNULOADER run (usb) ==",
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "run2.log"))
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(rec["run_count"], 2)
        self.assertIn("run_count=2", rec["strict_failures"])

    def test_p0_rejects_timer_spoofed_only_in_boot_args(self) -> None:
        log = VALID_P0_LOG.replace(" loader_return_after=180", "", 1).replace(
            "== KERNEL LOG ==\n",
            "== KERNEL LOG ==\nBoot args: loader_return_after=180\n",
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "spoof.log"))
        self.assertEqual(rec["timer_sec"], 180)
        self.assertIsNone(rec["cmdline_timer_sec"])
        self.assertFalse(rec["strict_ok"])
        self.assertIn("missing_cmdline_timer_sec", rec["strict_failures"])

    def test_p0_ignores_tl_before_kernel_log_for_short_session(self) -> None:
        log = (
            "tl: h at 100000000 hottest 600 sensor 2\n"
            + VALID_P0_LOG.replace(
                "tl: h at 100000000 hottest 650 sensor 2\n",
                "tl: h at 250000000 hottest 650 sensor 2\n",
                1,
            )
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "pretl.log"))
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(rec["tl_duration_us"], 29_500_000)
        self.assertTrue(
            any(f.startswith("tl_duration_short=") for f in rec["strict_failures"])
        )

    def test_gpu_submit_reject_literal_marker_fails_strict_without_fake_sizes(self) -> None:
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            "HakiosGPU: gpu-submit-reject on channel 0\n--- loader_return_after expired ---",
        )
        rec = report.parse_log_lines(log.splitlines(), "gpurej.log")
        self.assertTrue(rec["gpu_submit_reject_marker"])
        self.assertEqual(rec["gpu_submit_rejections"], [])
        self.assertFalse(rec["strict_ok"])
        self.assertIn("gpu_submit_rejected", rec["strict_failures"])

    def test_p0_thermal_critical_missing_and_reached(self) -> None:
        no_crit = VALID_P0_LOG.replace(
            "thermal: onyx: trip 70.0 C, clear 62.0 C, critical 95.0 C; the groups at rows 14 20 22 22\n",
            "",
        )
        rec_no = report.apply_p0_checks(report.parse_log_lines(no_crit.splitlines(), "nocrit.log"))
        self.assertFalse(rec_no["strict_ok"])
        self.assertIn("missing_thermal_critical", rec_no["strict_failures"])

        hit_crit = VALID_P0_LOG.replace(
            "tl: h at 279500000 hottest 720 sensor 2",
            "tl: h at 279500000 hottest 950 sensor 2",
        )
        rec_hit = report.apply_p0_checks(report.parse_log_lines(hit_crit.splitlines(), "hitcrit.log"))
        self.assertFalse(rec_hit["strict_ok"])
        self.assertIn("thermal_critical_reached", rec_hit["strict_failures"])

    def test_merge_truncated_hakios_name_both_orders_and_repeat(self) -> None:
        hakios_line = "hakios: crash ReportCrashServi[283] signal 10 pc 1 lr 2 sp 3 far 0\n"
        exec_line = "exec: ReportCrashService[283] ends by signal 10 from 0xffff\n"
        for label, body in (
            ("hakios_first", hakios_line + exec_line + "--- kept lines ---\n" + hakios_line + exec_line),
            ("exec_first", exec_line + hakios_line + "--- kept lines ---\n" + exec_line + hakios_line),
        ):
            rec = report.parse_log_lines((VALID_LOG + body).splitlines(), label)
            self.assertFalse(rec["strict_ok"])
            self.assertEqual(
                rec["service_crashes"],
                [
                    {
                        "process": "ReportCrashService",
                        "pid": 283,
                        "signal": 10,
                        "sources": ["exec", "hakios"],
                    }
                ],
            )
            self.assertIn("service_crashes=1", rec["strict_failures"])

    def test_merge_truncated_hakios_name_negative_cases(self) -> None:
        # Ambiguous continuation (two distinct >16-char exec names sharing the 16-char prefix)
        ambig = VALID_LOG + (
            "hakios: crash ReportCrashServi[283] signal 10 pc 1 lr 2 sp 3 far 0\n"
            "exec: ReportCrashServiceA[283] ends by signal 10 from 0xffff\n"
            "exec: ReportCrashServiceB[283] ends by signal 10 from 0xffff\n"
        )
        rec_ambig = report.parse_log_lines(ambig.splitlines(), "ambig.log")
        self.assertEqual(len(rec_ambig["service_crashes"]), 3)

        # Different PID or different signal or different prefix -> do not merge
        diff = VALID_LOG + (
            "hakios: crash ReportCrashServi[283] signal 10 pc 1 lr 2 sp 3 far 0\n"
            "exec: ReportCrashService[284] ends by signal 10 from 0xffff\n"
            "exec: ReportCrashService[283] ends by signal 11 from 0xffff\n"
            "exec: OtherCrashService[283] ends by signal 10 from 0xffff\n"
        )
        rec_diff = report.parse_log_lines(diff.splitlines(), "diff.log")
        self.assertEqual(len(rec_diff["service_crashes"]), 4)

        # Short name has its own exec source -> do not merge into longer name
        own_exec = VALID_LOG + (
            "hakios: crash ReportCrashServi[283] signal 10 pc 1 lr 2 sp 3 far 0\n"
            "exec: ReportCrashServi[283] ends by signal 10 from 0xffff\n"
            "exec: ReportCrashService[283] ends by signal 10 from 0xffff\n"
        )
        rec_own = report.parse_log_lines(own_exec.splitlines(), "own.log")
        self.assertEqual(len(rec_own["service_crashes"]), 2)
        by_name = {c["process"]: c["sources"] for c in rec_own["service_crashes"]}
        self.assertEqual(by_name["ReportCrashServi"], ["exec", "hakios"])
        self.assertEqual(by_name["ReportCrashService"], ["exec"])

    def test_merge_truncated_names_isolated_across_logs(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "short_only.log"
            p2 = Path(td) / "full_only.log"
            p1.write_text(
                VALID_LOG
                + "hakios: crash ReportCrashServi[283] signal 10 pc 1 lr 2 sp 3 far 0\n",
                encoding="utf-8",
            )
            p2.write_text(
                VALID_LOG
                + "exec: ReportCrashService[283] ends by signal 10 from 0xffff\n",
                encoding="utf-8",
            )
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = report.main(["--json", "--strict", str(p1), str(p2)])
            self.assertEqual(rc, 1)
            data = json.loads(buf.getvalue())
            self.assertEqual(
                data[0]["service_crashes"],
                [
                    {
                        "process": "ReportCrashServi",
                        "pid": 283,
                        "signal": 10,
                        "sources": ["hakios"],
                    }
                ],
            )
            self.assertEqual(
                data[1]["service_crashes"],
                [
                    {
                        "process": "ReportCrashService",
                        "pid": 283,
                        "signal": 10,
                        "sources": ["exec"],
                    }
                ],
            )

    def test_ramfs_shared_cap_hard_failure_and_shared_ok_with_suffix(self) -> None:
        cap_log = VALID_LOG + (
            "ramfs: alloc kind=shared-cap wait=1 kr=3 count=1 "
            "slabs=128 room=128 shared=256 shared_peak=256 pages_in_use=16123 slab_pages=128\n"
        )
        rec_cap = report.parse_log_lines(cap_log.splitlines(), "cap.log")
        self.assertEqual(rec_cap["ramfs_events"], {"shared-cap": 1})
        self.assertFalse(rec_cap["strict_ok"])
        self.assertIn("ramfs_event:shared-cap=1", rec_cap["strict_failures"])

        ok_log = VALID_LOG + (
            "ramfs: alloc kind=shared-ok wait=0 kr=0 count=8 "
            "slabs=16 room=64 shared=8 shared_peak=8 pages_in_use=1024 slab_pages=128\n"
        )
        rec_ok = report.parse_log_lines(ok_log.splitlines(), "ok.log")
        self.assertEqual(rec_ok["ramfs_events"], {"shared-ok": 8})
        self.assertTrue(rec_ok["strict_ok"], rec_ok["strict_failures"])

    def test_watchdog_request_and_exit_both_orders_and_kept_repeats(self) -> None:
        req = "exec: SIGKILL to AegirPoster[329] from runningboardd[29], reason namespace 10 code 0x8badf00d\n"
        ex = "exec: AegirPoster[329] ends by signal 9, reason namespace 10 code 0x8badf00d, from 0xfffffff0079d18d4\n"
        for label, body in (
            ("req_first", req + ex + "--- kept lines ---\n" + req + ex + "--- end of kept lines ---\n"),
            ("exit_first", ex + req + "--- kept lines ---\n" + ex + req + "--- end of kept lines ---\n"),
        ):
            rec = report.parse_log_lines((VALID_LOG + body).splitlines(), label)
            self.assertFalse(rec["strict_ok"])
            self.assertEqual(
                rec["watchdog_events"],
                [{"process": "AegirPoster", "pid": 329, "sources": ["exit", "request"]}],
            )
            self.assertIn("watchdog_events=1", rec["strict_failures"])
            self.assertEqual(rec["service_crashes"], [])
            text = report.format_text(rec)
            self.assertIn("watchdog_events: total=1 exit_confirmed=1", text)
            self.assertIn("AegirPoster[329](exit+request)", text)

    def test_watchdog_exit_only_and_request_only_with_different_exit_reason(self) -> None:
        log = VALID_LOG + (
            "exec: AegirPoster[329] ends by signal 9, reason namespace 10 code 0x8badf00d, from 0xffff\n"
            "exec: SIGKILL to MercuryPosterExtension[368] from runningboardd[29], reason namespace 10 code 0x8badf00d\n"
            "exec: MercuryPosterExtension[368] ends by signal 9, reason namespace 15 code 0x0, from 0xffff\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "wd_mixed.log")
        self.assertFalse(rec["strict_ok"])
        self.assertEqual(
            rec["watchdog_events"],
            [
                {"process": "AegirPoster", "pid": 329, "sources": ["exit"]},
                {"process": "MercuryPosterExtension", "pid": 368, "sources": ["request"]},
            ],
        )
        self.assertIn("watchdog_events=2", rec["strict_failures"])
        self.assertEqual(rec["service_crashes"], [])
        self.assertEqual(len(rec["service_sigkills"]), 2)
        text = report.format_text(rec)
        self.assertIn("watchdog_events: total=2 exit_confirmed=1", text)
        self.assertIn("AegirPoster[329](exit)", text)
        self.assertIn("MercuryPosterExtension[368](request)", text)

    def test_watchdog_non_matching_namespace_code_and_plain_sigkill_ignored(self) -> None:
        log = VALID_LOG + (
            "exec: SIGKILL to WeatherWidget[220] from runningboardd[29], reason namespace 20 code 0x3e9\n"
            "exec: WeatherWidget[220] ends by signal 9, reason namespace 20 code 0x3e9, from 0xffff\n"
            "exec: SIGKILL to OtherProc[221] from runningboardd[29], reason namespace 10 code 0xdeadbeef\n"
            "exec: OtherProc[221] ends by signal 9, reason namespace 10 code 0xdeadbeef, from 0xffff\n"
            "exec: PlainProc[222] ends by signal 9 from 0xffff\n"
            "exec: SIGKILL to Mismatched[223] ends by signal 9, reason namespace 10 code 0x8badf00d\n"
        )
        rec = report.parse_log_lines(log.splitlines(), "wd_neg.log")
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["watchdog_events"], [])
        self.assertEqual(len(rec["service_sigkills"]), 3)

    def test_watchdog_glued_nul_and_separate_files(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            p1 = Path(td) / "wd1.log"
            p2 = Path(td) / "wd2.log"
            p1.write_text(
                VALID_LOG
                + "prefix123exec: SIGKILL to AegirPoster[424] from runningboardd[29], reason namespace 10 code 0x8BADF00D\n",
                encoding="utf-8",
            )
            p2.write_text(
                VALID_LOG
                + "exec: AegirPoster[424] ends by signal 9, reason namespace 10 code 0x8bad\x00f00d, from 0xffff\n",
                encoding="utf-8",
            )
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = report.main(["--json", "--strict", str(p1), str(p2)])
            self.assertEqual(rc, 1)
            data = json.loads(buf.getvalue())
            self.assertEqual(
                data[0]["watchdog_events"],
                [{"process": "AegirPoster", "pid": 424, "sources": ["request"]}],
            )
            self.assertEqual(
                data[1]["watchdog_events"],
                [{"process": "AegirPoster", "pid": 424, "sources": ["exit"]}],
            )

    def test_fb_windows_boundaries_missing_pauses_duplicates_zero_glued_and_weighting(self) -> None:
        pre = (
            "MiniIOMobileFramebuffer: 99 frames in 5000 ms (19 a second), 100 us each in the driver, after 10 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 9 pauses\n"
        )
        body = (
            # Window 1 (older than last 6)
            "MiniIOMobileFramebuffer: 10 frames in 5000 ms (2 a second), 500 us each in the driver, after 50 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 5 pauses\n"
            # Window 2 (zero elapsed_ms -> fps=None, excluded from last6 complete)
            "MiniIOMobileFramebuffer: 0 frames in 0 ms (0 a second), 0 us each in the driver, after 0 us waiting for the GPU\n"
            # Window 3 (identical to window 4)
            "MiniIOMobileFramebuffer: 50 frames in 5000 ms (10 a second), 1000 us each in the driver, after 200 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 40 pauses\n"
            # Window 4 (identical consecutive window, missing pauses in the middle)
            "MiniIOMobileFramebuffer: 50 frames in 5000 ms (10 a second), 1000 us each in the driver, after 200 us waiting for the GPU\n"
            # Window 5 (glued pausestl:)
            "MiniIOMobileFramebuffer: 60 frames in 5000 ms (12 a second), 1100 us each in the driver, after 300 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 2 times under 10 ms; 35 pausestl: h at 200000000 hottest 650\n"
            # Kept lines section (must be excluded)
            "--- kept lines (dtouch, hakios26, exec), again ---\n"
            "MiniIOMobileFramebuffer: 77 frames in 5000 ms (15 a second), 100 us each in the driver, after 10 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 7 pauses\n"
            "--- end of kept lines ---\n"
            # Windows 6, 7, 8 (complete last6 = windows 3,4,5,6,7,8)
            "MiniIOMobileFramebuffer: 55 frames in 5000 ms (11 a second), 1200 us each in the driver, after 400 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 30 pauses\n"
            "MiniIOMobileFramebuffer: 45 frames in 5000 ms (9 a second), 1300 us each in the driver, after 500 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 42 pauses\n"
            "MiniIOMobileFramebuffer: 40 frames in 5000 ms (8 a second), 1400 us each in the driver, after 600 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 43 pauses\n"
        )
        post_exp = (
            "MiniIOMobileFramebuffer: 88 frames in 5000 ms (17 a second), 100 us each in the driver, after 10 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 8 pauses\n"
        )
        post_kbuf = (
            "MiniIOMobileFramebuffer: 66 frames in 5000 ms (13 a second), 100 us each in the driver, after 10 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: from one frame to the next: 1 times under 10 ms; 6 pauses\n"
        )
        log = pre + VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            body + "--- loader_return_after expired ---\n" + post_exp,
            1,
        ).replace(
            "--- kernel message buffer ---",
            "--- kernel message buffer ---\n" + post_kbuf,
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "fb.log"))
        # Low FPS must not fail strict or P0
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        wins = rec["fb_windows"]
        self.assertEqual(len(wins), 8)
        self.assertIsNone(wins[1]["fps"])
        self.assertEqual(wins[2]["frames"], 50)
        self.assertEqual(wins[2]["pauses_ge90"], 40)
        self.assertEqual(wins[3]["frames"], 50)
        self.assertIsNone(wins[3]["pauses_ge90"])
        self.assertEqual(wins[4]["pauses_ge90"], 35)
        s = rec["fb_windows_summary"]
        self.assertEqual(s["window_count"], 8)
        self.assertEqual(s["total_frames"], 310)
        self.assertEqual(s["total_elapsed_ms"], 35000)
        self.assertEqual(s["pauses_reports"], 6)
        self.assertEqual(s["observed_pauses_ge90"], 195)
        self.assertEqual(s["last6_count"], 6)
        self.assertEqual(s["last6_frames"], 300)
        self.assertEqual(s["last6_elapsed_ms"], 30000)
        self.assertAlmostEqual(s["last6_weighted_fps"], 10.0, places=5)
        self.assertEqual(s["last6_pauses_reports"], 5)
        self.assertEqual(s["last6_observed_pauses_ge90"], 190)

    def test_fb_windows_absent_returns_none_not_zero(self) -> None:
        rec = report.apply_p0_checks(report.parse_log_lines(VALID_P0_LOG.splitlines(), "nofb.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["fb_windows"], [])
        s = rec["fb_windows_summary"]
        self.assertEqual(s["window_count"], 0)
        self.assertIsNone(s["total_frames"])
        self.assertIsNone(s["total_elapsed_ms"])
        self.assertEqual(s["pauses_reports"], 0)
        self.assertIsNone(s["observed_pauses_ge90"])
        self.assertEqual(s["last6_count"], 0)
        self.assertIsNone(s["last6_weighted_fps"])
        self.assertIsNone(s["last6_observed_pauses_ge90"])
        self.assertIn("fb_windows: none", report.format_text(rec))

    def test_dprof_backboardd_absent_and_present_no_addresses_in_json(self) -> None:
        rec_absent = report.parse_log_lines(VALID_P0_LOG.splitlines(), "nodprof.log")
        self.assertEqual(rec_absent["dprof_backboardd_lines"], 0)
        self.assertEqual(rec_absent["dprof_backboardd_samples"], 0)
        self.assertNotIn("dprof_backboardd:", report.format_text(rec_absent))

        dprof_block = (
            "dprof: images 12, shared cache at 0x180000000 slide 0x1111000, kernel slide 0x2222000\n"
            "dprof: image 0x104000000 /usr/libexec/backboardd\n"
            "dprof: backboardd: 120 samples (95 in user code), 0 lost\n"
            "dprof: u 0x18aabbcc0 45\n"
            "dprof: backboardd: 80 samples (60 in user code), 2 lost\n"
            "dprof: k 0xfffffff007123456 12\n"
        )
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            dprof_block + "--- loader_return_after expired ---",
            1,
        ).replace(
            "--- kernel message buffer ---",
            "--- kernel message buffer ---\ndprof: backboardd: 999 samples (10 in user code), 0 lost\n",
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "dprof.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["dprof_backboardd_lines"], 2)
        self.assertEqual(rec["dprof_backboardd_samples"], 200)
        dumped = json.dumps(rec)
        self.assertNotIn("0x18aabbcc0", dumped)
        self.assertNotIn("0xfffffff007123456", dumped)
        self.assertNotIn("0x104000000", dumped)
        self.assertIn("dprof_backboardd: lines=2 samples=200", report.format_text(rec))

    def test_p0_insufficient_fb_progress_22_40_45_pattern_only_p0(self) -> None:
        log = VALID_P0_LOG.replace(
            "MiniIOMobileFramebuffer: flipping: 120 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            "MiniIOMobileFramebuffer: 3 frames in 39557 ms (0 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: flipping: 2 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            1,
        )
        rec_strict = report.parse_log_lines(log.splitlines(), "hang.log")
        self.assertTrue(rec_strict["strict_ok"], rec_strict["strict_failures"])
        self.assertEqual(rec_strict["fb_windows_summary"]["fb_shown_max"], 2)

        rec_p0 = report.apply_p0_checks(rec_strict)
        self.assertFalse(rec_p0["strict_ok"])
        self.assertEqual(rec_p0["strict_failures"], ["insufficient_fb_progress"])
        text = report.format_text(rec_p0)
        self.assertIn("fb_shown_max=2", text)
        self.assertIn("fb_progress: insufficient", text)

    def test_p0_fb_progress_boundaries_no_double_count_and_two_windows(self) -> None:
        base_no_shown = VALID_P0_LOG.replace(
            "MiniIOMobileFramebuffer: flipping: 120 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            "MiniIOMobileFramebuffer: flipping: 0 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            1,
        )

        # Boundary 5 vs 6 via fb_shown_max alone
        shown5 = VALID_P0_LOG.replace("120 frames shown", "5 frames shown", 1)
        rec_s5 = report.apply_p0_checks(report.parse_log_lines(shown5.splitlines(), "s5.log"))
        self.assertEqual(rec_s5["strict_failures"], ["insufficient_fb_progress"])

        shown6 = VALID_P0_LOG.replace("120 frames shown", "6 frames shown", 1)
        rec_s6 = report.apply_p0_checks(report.parse_log_lines(shown6.splitlines(), "s6.log"))
        self.assertTrue(rec_s6["strict_ok"], rec_s6["strict_failures"])

        # Boundary 5 vs 6 via fb_windows alone
        win5 = base_no_shown.replace(
            "--- loader_return_after expired ---",
            "MiniIOMobileFramebuffer: 5 frames in 5000 ms (1 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "--- loader_return_after expired ---",
            1,
        )
        rec_w5 = report.apply_p0_checks(report.parse_log_lines(win5.splitlines(), "w5.log"))
        self.assertEqual(rec_w5["strict_failures"], ["insufficient_fb_progress"])

        win6 = base_no_shown.replace(
            "--- loader_return_after expired ---",
            "MiniIOMobileFramebuffer: 6 frames in 5000 ms (1 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "--- loader_return_after expired ---",
            1,
        )
        rec_w6 = report.apply_p0_checks(report.parse_log_lines(win6.splitlines(), "w6.log"))
        self.assertTrue(rec_w6["strict_ok"], rec_w6["strict_failures"])

        # No double counting: 3+2 and 4+4 must both fail
        for wf, sf in ((3, 2), (4, 4)):
            combo = VALID_P0_LOG.replace("120 frames shown", f"{sf} frames shown", 1).replace(
                "--- loader_return_after expired ---",
                f"MiniIOMobileFramebuffer: {wf} frames in 5000 ms (1 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
                "--- loader_return_after expired ---",
                1,
            )
            rec_c = report.apply_p0_checks(report.parse_log_lines(combo.splitlines(), f"c_{wf}_{sf}.log"))
            self.assertEqual(rec_c["strict_failures"], ["insufficient_fb_progress"])

        # Two separate windows summing to >5 pass
        two_wins = base_no_shown.replace(
            "--- loader_return_after expired ---",
            "MiniIOMobileFramebuffer: 3 frames in 5000 ms (0 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: 3 frames in 5000 ms (0 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "--- loader_return_after expired ---",
            1,
        )
        rec_2w = report.apply_p0_checks(report.parse_log_lines(two_wins.splitlines(), "2w.log"))
        self.assertTrue(rec_2w["strict_ok"], rec_2w["strict_failures"])

    def test_p0_fb_progress_rejects_zero_elapsed_absent_post_expired_and_kept(self) -> None:
        base_no_shown = VALID_P0_LOG.replace(
            "MiniIOMobileFramebuffer: flipping: 120 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            "MiniIOMobileFramebuffer: flipping: 0 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            1,
        )

        # Zero elapsed_ms window must not count
        zero_ms = base_no_shown.replace(
            "--- loader_return_after expired ---",
            "MiniIOMobileFramebuffer: 20 frames in 0 ms (0 a second), 0 us each in the driver, after 0 us waiting for the GPU\n"
            "--- loader_return_after expired ---",
            1,
        )
        rec_z = report.apply_p0_checks(report.parse_log_lines(zero_ms.splitlines(), "zero.log"))
        self.assertEqual(rec_z["strict_failures"], ["insufficient_fb_progress"])

        # Completely absent fb_shown and fb_windows
        absent = VALID_P0_LOG.replace(
            "MiniIOMobileFramebuffer: flipping: 120 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns",
            "MiniIOMobileFramebuffer: 0 flushes not taken in 25 ms; 0 underruns",
            1,
        )
        rec_a = report.apply_p0_checks(report.parse_log_lines(absent.splitlines(), "absent.log"))
        self.assertIsNone(rec_a["fb_windows_summary"]["fb_shown_max"])
        self.assertEqual(rec_a["strict_failures"], ["insufficient_fb_progress"])

        # Post-expired, kept, and kernel buffer lines must not count as progress
        fake_progress = base_no_shown.replace(
            "--- loader_return_after expired ---",
            "--- kept lines ---\n"
            "MiniIOMobileFramebuffer: 50 frames in 5000 ms (10 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: flipping: 50 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns\n"
            "--- end of kept lines ---\n"
            "--- loader_return_after expired ---\n"
            "MiniIOMobileFramebuffer: 60 frames in 5000 ms (12 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: flipping: 60 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns\n",
            1,
        ).replace(
            "--- kernel message buffer ---",
            "--- kernel message buffer ---\n"
            "MiniIOMobileFramebuffer: 70 frames in 5000 ms (14 a second), 500 us each in the driver, after 100 us waiting for the GPU\n"
            "MiniIOMobileFramebuffer: flipping: 70 frames shown by address, 0 of them the window server's surfaces as they are (scanout); 0 flushes not taken in 25 ms; 0 underruns\n",
            1,
        )
        rec_f = report.apply_p0_checks(report.parse_log_lines(fake_progress.splitlines(), "fake.log"))
        self.assertEqual(rec_f["fb_windows_summary"]["fb_shown_max"], 0)
        self.assertEqual(rec_f["fb_windows"], [])
        self.assertEqual(rec_f["strict_failures"], ["insufficient_fb_progress"])

    def test_chronod_ustacks_headers_dedup_missing_and_no_address_leak(self) -> None:
        rec_none = report.parse_log_lines(VALID_P0_LOG.splitlines(), "nochrono.log")
        self.assertEqual(rec_none["chronod_ustacks_headers"], 0)
        self.assertFalse(rec_none["chronod_ustacks_no_process"])
        self.assertNotIn("chronod_ustacks:", report.format_text(rec_none))

        ustacks_body = (
            "ustacks: chronod[49] 12 threads, shared cache slide 0x1a6c000, uptime 55.000, at 168000000\n"
            "  thread 0x201 com.apple.chrono.secret: 0x18bf91f50 0x1af3e789c\n"
            "ustacks: chronod[49] 12 threads, shared cache slide 0x1a6c000, uptime 55.000, at 168000000\n"
            "ustacks: chronod[49] 14 threads, shared cache slide 0x1a6c000, uptime 85.000, at 198000000\n"
            "ustacks: chronod[52] 10 threads, shared cache slide 0x2b7d000, uptime 115.000, at 198000000\n"
        )
        kbuf_body = (
            "ustacks: chronod[49] 12 threads, shared cache slide 0x1a6c000, uptime 55.000, at 168000000\n"
            "ustacks: chronod[52] 10 threads, shared cache slide 0x2b7d000, uptime 145.000, at 228000000\n"
            "ustacks: no process called chronod\n"
        )
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            ustacks_body + "--- loader_return_after expired ---",
            1,
        ).replace(
            "--- kernel message buffer ---",
            "--- kernel message buffer ---\n" + kbuf_body,
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "chrono.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["chronod_ustacks_headers"], 4)
        self.assertTrue(rec["chronod_ustacks_no_process"])
        dumped = json.dumps(rec)
        self.assertNotIn("0x1a6c000", dumped)
        self.assertNotIn("0x2b7d000", dumped)
        self.assertNotIn("0x18bf91f50", dumped)
        self.assertNotIn("com.apple.chrono.secret", dumped)
        self.assertIn("chronod_ustacks: unique_headers=4 no_process=True", report.format_text(rec))

    def test_fps_summary_empty_log(self) -> None:
        rec = report.apply_p0_checks(report.parse_log_lines(VALID_P0_LOG.splitlines(), "nofps.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(rec["fps_windows"], [])
        s = rec["fps_summary"]
        self.assertEqual(s["window_count"], 0)
        self.assertEqual(s["total_frames"], 0)
        self.assertEqual(s["moving_frames"], 0)
        self.assertEqual(s["moving_ms"], 0)
        self.assertIsNone(s["weighted_moving_fps"])
        self.assertIsNone(s["longest_ms_max"])
        self.assertEqual(s["over_20_total"], 0)
        self.assertEqual(s["over_34_total"], 0)
        self.assertIsNone(s["over_20_ratio"])
        self.assertIsNone(s["over_34_ratio"])
        text = report.format_text(rec)
        self.assertIn("fps: windows=0 weighted_moving_fps=n/a", text)

    def test_fps_dedup_kept_kbuf_expired_and_pre_kernel_boundaries(self) -> None:
        pre = "fps: 10.0: 5 frames, 50.0 a second while moving (5 in 100 ms), longest 18 ms, 0 over 20 ms, 0 over 34\n"
        body = (
            "fps: 229.5: 100 frames, 50.0 a second while moving (50 in 1000 ms), longest 22 ms, 2 over 20 ms, 1 over 34\n"
            # Duplicate timestamp (must be ignored, keeping first occurrence)
            "fps: 229.5: 999 frames, 99.0 a second while moving (999 in 1000 ms), longest 99 ms, 99 over 20 ms, 99 over 34\n"
            "--- kept lines ---\n"
            "fps: 230.5: 80 frames, 40.0 a second while moving (40 in 1000 ms), longest 30 ms, 4 over 20 ms, 2 over 34\n"
            "--- end of kept lines ---\n"
            "fps: 231.5: 60 frames, 60.0 a second while moving (30 in 500 ms), longest 19 ms, 0 over 20 ms, 0 over 34\n"
        )
        post_exp = "fps: 305.0: 70 frames, 35.0 a second while moving (35 in 1000 ms), longest 40 ms, 5 over 20 ms, 3 over 34\n"
        post_kbuf = "fps: 306.0: 70 frames, 35.0 a second while moving (35 in 1000 ms), longest 40 ms, 5 over 20 ms, 3 over 34\n"
        log = (
            pre
            + VALID_P0_LOG.replace(
                "--- loader_return_after expired ---",
                body + "--- loader_return_after expired ---\n" + post_exp,
                1,
            ).replace(
                "--- kernel message buffer ---",
                "--- kernel message buffer ---\n" + post_kbuf,
                1,
            )
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "fps_bounds.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(len(rec["fps_windows"]), 2)
        self.assertEqual(rec["fps_windows"][0]["t_s"], 229.5)
        self.assertEqual(rec["fps_windows"][0]["frames"], 100)
        self.assertEqual(rec["fps_windows"][1]["t_s"], 231.5)
        s = rec["fps_summary"]
        self.assertEqual(s["window_count"], 2)
        self.assertEqual(s["total_frames"], 160)
        self.assertEqual(s["moving_frames"], 80)
        self.assertEqual(s["moving_ms"], 1500)
        self.assertAlmostEqual(s["weighted_moving_fps"], 1000.0 * 80 / 1500, places=5)
        self.assertEqual(s["longest_ms_max"], 22)
        self.assertEqual(s["over_20_total"], 2)
        self.assertEqual(s["over_34_total"], 1)
        self.assertAlmostEqual(s["over_20_ratio"], 2 / 80, places=6)
        self.assertAlmostEqual(s["over_34_ratio"], 1 / 80, places=6)

    def test_fps_weighted_different_window_lengths_and_truncated_tail(self) -> None:
        body = (
            # Window 1: 10 moving frames in 200 ms (50 fps)
            "fps: 150.0: 15 frames, 50.0 a second while moving (10 in 200 ms), longest 21 ms, 1 over 20 ms, 0 over 34\n"
            # Window 2: 90 moving frames in 3000 ms (30 fps) -> weighted = 100*1000/3200 = 31.25 (unweighted avg would be 40)
            "fps: 155.0: 100 frames, 30 a second while moving (90 in 3000 ms), longest 45 ms, 9 over 20 ms, 4 over 34\n"
            # Truncated tail (must be ignored without raising)
            "fps: 160.0: 50 frames, 50.0 a second while moving (25 in 500 ms), longest 18 ms, 0 over 20\n"
            "fps: 161.0: 10 frames, 20.0 a second while moving (5 in\n"
        )
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            body + "--- loader_return_after expired ---",
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "fps_weight.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        s = rec["fps_summary"]
        self.assertEqual(s["window_count"], 2)
        self.assertEqual(s["total_frames"], 115)
        self.assertEqual(s["moving_frames"], 100)
        self.assertEqual(s["moving_ms"], 3200)
        self.assertAlmostEqual(s["weighted_moving_fps"], 31.25, places=5)
        self.assertEqual(s["longest_ms_max"], 45)
        self.assertEqual(s["over_20_total"], 10)
        self.assertEqual(s["over_34_total"], 4)
        self.assertAlmostEqual(s["over_20_ratio"], 0.10, places=6)
        self.assertAlmostEqual(s["over_34_ratio"], 0.04, places=6)
        text = report.format_text(rec)
        self.assertIn("weighted_moving_fps=31.25", text)

    def test_fps_pause_zero_moving_ms(self) -> None:
        body = (
            "fps: 200.0: 3 frames, 0.0 a second while moving (0 in 0 ms), longest 16 ms, 0 over 20 ms, 0 over 34\n"
            "fps: 205.0: 2 frames, 0 a second while moving (0 in 0 ms), longest 25 ms, 0 over 20 ms, 0 over 34\n"
        )
        log = VALID_P0_LOG.replace(
            "--- loader_return_after expired ---",
            body + "--- loader_return_after expired ---",
            1,
        )
        rec = report.apply_p0_checks(report.parse_log_lines(log.splitlines(), "fps_pause.log"))
        self.assertTrue(rec["strict_ok"], rec["strict_failures"])
        self.assertEqual(len(rec["fps_windows"]), 2)
        self.assertIsNone(rec["fps_windows"][0]["moving_fps"])
        self.assertIsNone(rec["fps_windows"][1]["moving_fps"])
        s = rec["fps_summary"]
        self.assertEqual(s["window_count"], 2)
        self.assertEqual(s["total_frames"], 5)
        self.assertEqual(s["moving_frames"], 0)
        self.assertEqual(s["moving_ms"], 0)
        self.assertIsNone(s["weighted_moving_fps"])
        self.assertEqual(s["longest_ms_max"], 25)
        self.assertIsNone(s["over_20_ratio"])
        self.assertIsNone(s["over_34_ratio"])
        text = report.format_text(rec)
        self.assertIn("weighted_moving_fps=n/a", text)


if __name__ == "__main__":
    unittest.main()
