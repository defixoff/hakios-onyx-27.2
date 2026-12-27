#!/usr/bin/env python3
"""Parse Darwin 27.2 Onyx boot logs and produce structured stability reports."""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

RE_TIMER = re.compile(r"\bloader_return_after=(\d+)\b")
RE_EXPIRED = re.compile(r"---\s*loader_return_after expired\s*---")
RE_END_MARKER = re.compile(r"==\s*END OF LOG\s*==")
RE_PANIC = re.compile(r"panic\(cpu\b|Kernel panic\b")
RE_CRASH = re.compile(
    r"hakios:\s+crash\s+(\S+)\[(\d+)\]\s+signal\s+(\d+)\s+pc\s+([0-9a-fA-F]+)\s+lr\s+([0-9a-fA-F]+)"
)
RE_UI_EXIT = re.compile(
    r"exec:\s+(backboardd|SpringBoard)\[(\d+)\]\s+ends by signal\s+(\d+)\b"
)
PROC_ALIAS = {
    "iconservicesagen": "iconservicesagent",
    "WidgetRenderer_D": "WidgetRenderer_Default",
}
RE_EVENT = re.compile(
    r"(?:hakios:\s+crash\s+|exec:\s+|userabort:\s+)"
    r"(?P<proc>[\w.+-]+)\[(?P<pid>\d+)\]\s+"
    r"(?:(?:ends by )?signal\s+(?P<sig>\d+)\b|(?P<abort>aborts)\b)"
)
RE_WATCHDOG = re.compile(
    r"exec:\s+(?:(?P<request>SIGKILL to)\s+)?(?P<proc>[\w.+-]+)\[(?P<pid>\d+)\]\s+"
    r"(?P<action>from runningboardd\[\d+\]|ends by signal 9),\s*"
    r"reason namespace 10 code 0[xX]8[bB][aA][dD][fF]00[dD]\b"
)
RE_FB_WINDOW = re.compile(
    r"MiniIOMobileFramebuffer: (\d+) frames in (\d+) ms "
    r"\(\d+ a second\), (\d+) us each in the driver, after (\d+) us waiting for the GPU"
)
RE_FB_SHOWN = re.compile(
    r"MiniIOMobileFramebuffer:\s+flipping:\s+(\d+) frames shown by address\b"
)
RE_FB_PAUSES = re.compile(
    r"MiniIOMobileFramebuffer: from one frame to the next:[^\r\n]*?; (\d+) pauses"
)
RE_FPS_LINE = re.compile(
    r"fps:\s+(\d+\.\d+):\s+(\d+)\s+frames,\s+\d+(?:\.\d+)?\s+a second while moving\s+"
    r"\((\d+)\s+in\s+(\d+)\s+ms\),\s+longest\s+(\d+)\s+ms,\s+(\d+)\s+over 20 ms,\s+(\d+)\s+over 34\b"
)
RE_DPROF_BACKBOARDD = re.compile(r"dprof:\s+backboardd:\s+(\d+)\s+samples\b")
RE_USTACKS_CHRONOD = re.compile(
    r"ustacks:\s+chronod\[(\d+)\]\s+\d+\s+threads,\s+shared cache slide\s+0x[0-9a-fA-F]+,\s+uptime\s+\d+(?:\.\d+)?,\s+at\s+(\d+)\b"
)
RE_USTACKS_NO_CHRONOD = re.compile(r"ustacks:\s+no process called chronod\b")
RE_KEPT_START = re.compile(r"---\s*kept lines\b")
RE_KEPT_END = re.compile(r"---\s*end of kept lines\s*---")
RE_TL = re.compile(r"tl: h at (\d+) hottest (\d+)\b")
RE_REJECT = re.compile(
    r"HakiosGPU: a submission of (\d+) command buffers in (\d+) buffers: not taken"
)
RE_FB_ERR = re.compile(r"(\d+) flushes not taken in 25 ms;\s*(\d+) underruns?")
RE_LIMIT = re.compile(r"held back (\d+) of (\d+)")
RE_POWER = re.compile(r"buttons: so far (\d+) presses of power")
RE_NETWORK = re.compile(r"the network is (NOT )?joined\b")
RE_THERMAL_CRIT = re.compile(r"thermal:.*critical\s+(\d+(?:\.\d+)?)\s*C\b")
RE_GMU_SLUMBER = re.compile(r"GMU accepted slumber")
RE_THP = re.compile(r"onyx-touch:\s+live THP")
RE_RENDER_LOSS = re.compile(r"\brender-loss\b", re.IGNORECASE)
RUN_MARKER = "== XNULOADER run (usb) =="
KERNEL_LOG_MARKER = "== KERNEL LOG =="
KERNEL_BUFFER_MARKER = "--- kernel message buffer ---"
P0_REQUIRED_CMDLINE_TOKENS = ("cpus=7", "bootcpu=1", "thermal=2")
P0_ALLOWED_FB_HZ_TOKENS = ("fb_hz=60", "fb_hz=120")
LIVE_MARKER = "== KERNEL LOG (the kernel is still running) =="
RE_NIL_URL = re.compile(
    r"NSInvalidArgumentException.*initFileURLWithPath:.*nil|\[NSURL initFileURLWithPath:\]:\s*nil",
    re.IGNORECASE,
)
RE_RAMFS_FAIL = re.compile(r"ramfs:\s+page allocation failed\s+\((\d+)\s+total\)")
RE_RAMFS_EVENT = re.compile(
    r"ramfs:\s+alloc\s+kind=([A-Za-z0-9_-]+)\s+wait=(\d+)\s+kr=(-?\d+)\s+count=(\d+)"
)
RE_SQLITE_FULL = re.compile(
    r"database or disk is full|NSSQLiteErrorDomain\s*=\s*13\b",
    re.IGNORECASE,
)
RE_M2V_DENIED = re.compile(
    r"(?:no metal2vulkan device.*PermissionDenied|m2v.*PermissionDenied|no private m2v cache directory)",
    re.IGNORECASE,
)
RE_ADRENO_BB = re.compile(r"HakiosMetal\[backboardd\s+\d+\]:.*Adreno.*825")
RE_THERMAL = re.compile(
    r"thermal:\s+(?:hottest sensor\s+)?(\d+(?:\.\d+)?)\s*C\b"
)
RE_FLIP_BUFFERS = re.compile(
    r"MiniIOMobileFramebuffer:\s+flipping:\s+(\d+)\s+frames\s+of\s+\d+\s+KB"
)
RE_SWAP5 = re.compile(r"MiniIOMobileFramebuffer:\s+swap\s+5\b")
RE_WIFI_RADIO = re.compile(r"wifi:\s+THE RADIO IS UP\b")

RAMFS_HARD_FAILURE_KINDS = frozenset({"meta", "table", "empty", "shared-fail", "shared-cap"})


def parse_log_lines(lines: list[str], label: str) -> dict[str, Any]:
    timer_sec: int | None = None
    cmdline_timer_sec: int | None = None
    expired = False
    end_marker = False
    live_snapshot = False
    panic = False
    sb_seen: set[tuple[str, int, int, str, str]] = set()
    bb_seen: set[tuple[str, int, int, str, str]] = set()
    springboard_crashes: list[dict[str, Any]] = []
    backboardd_crashes: list[dict[str, Any]] = []
    ui_seen: set[tuple[str, int, int]] = set()
    ui_signal_exits: list[dict[str, Any]] = []
    ui_useraborts: set[tuple[str, int]] = set()
    events: dict[tuple[str, int, int], set[str]] = {}
    watchdogs: dict[tuple[str, int], set[str]] = {}
    sigkill_seen: set[tuple[str, int]] = set()
    fb_windows: list[dict[str, Any]] = []
    fb_shown_max: int | None = None
    pending_fb_window: dict[str, Any] | None = None
    fps_windows: list[dict[str, Any]] = []
    seen_fps_ts: set[str] = set()
    in_kept_lines = False
    dprof_backboardd_lines = 0
    dprof_backboardd_samples = 0
    chronod_ustacks_seen: set[tuple[int, int]] = set()
    chronod_ustacks_no_process = False
    samples: dict[int, int] = {}
    tl_peak_tenths: int | None = None
    rejections: set[tuple[int, int]] = set()
    gpu_submit_reject_marker = False
    nil_url = False
    ramfs_failures_min: int | None = None
    ramfs_events: dict[str, int] = {}
    sqlite_full = False
    m2v_denied = False
    adreno825_backboardd = False
    thermal_sample: float | None = None
    thermal_critical_c: float | None = None
    thermal_limit_max: int | None = None
    thermal_limit_total: int | None = None
    flip_buffers: int | None = None
    swap5 = False
    wifi_radio = False
    wifi_joined: bool | None = None
    fb_flush_timeouts_max: int | None = None
    fb_underruns_max: int | None = None
    power_presses_max: int | None = None
    gmu_slumber = False
    touch_live_thp = False
    render_loss = False

    run_count = 0
    first_run_line: int | None = None
    cmdline_line: int | None = None
    cmdline_tokens: set[str] = set()
    first_kernel_log_line: int | None = None
    expired_line: int | None = None
    kernel_buffer_line: int | None = None
    end_line: int | None = None

    for idx, raw_line in enumerate(lines, 1):
        line = raw_line.replace("\x00", "")

        if RUN_MARKER in line:
            run_count += line.count(RUN_MARKER)
            if first_run_line is None:
                first_run_line = idx

        if cmdline_line is None and "cmdline:" in line:
            cmdline_line = idx
            after = line.split("cmdline:", 1)[1]
            cmdline_tokens = set(after.split()).intersection(
                set(P0_REQUIRED_CMDLINE_TOKENS) | set(P0_ALLOWED_FB_HZ_TOKENS)
            )
            m_cmd_timer = RE_TIMER.search(after)
            if m_cmd_timer:
                cmdline_timer_sec = int(m_cmd_timer.group(1))

        if first_kernel_log_line is None and KERNEL_LOG_MARKER in line:
            first_kernel_log_line = idx

        if timer_sec is None and (
            "cmdline:" in line or "boot-args" in line or "Boot args:" in line
        ):
            m = RE_TIMER.search(line)
            if m:
                timer_sec = int(m.group(1))

        if not expired and RE_EXPIRED.search(line):
            expired = True
            expired_line = idx
            pending_fb_window = None

        if kernel_buffer_line is None and KERNEL_BUFFER_MARKER in line:
            kernel_buffer_line = idx
            pending_fb_window = None

        if RE_KEPT_START.search(line):
            in_kept_lines = True
            pending_fb_window = None
        elif RE_KEPT_END.search(line):
            in_kept_lines = False
            pending_fb_window = None

        if not end_marker and RE_END_MARKER.search(line):
            end_marker = True
            end_line = idx

        if not panic and RE_PANIC.search(line):
            panic = True

        if LIVE_MARKER in line:
            live_snapshot = True

        if (
            first_kernel_log_line is not None
            and idx > first_kernel_log_line
            and not expired
            and not in_kept_lines
            and kernel_buffer_line is None
        ):
            for shown in RE_FB_SHOWN.finditer(line):
                fb_shown_max = max(fb_shown_max or 0, int(shown.group(1)))
            fb_matches: list[tuple[int, str, re.Match[str]]] = []
            for m_fbw in RE_FB_WINDOW.finditer(line):
                fb_matches.append((m_fbw.start(), "window", m_fbw))
            for m_fbp in RE_FB_PAUSES.finditer(line):
                fb_matches.append((m_fbp.start(), "pauses", m_fbp))
            fb_matches.sort(key=lambda item: item[0])
            for _, kind, m_fb in fb_matches:
                if kind == "window":
                    frames = int(m_fb.group(1))
                    elapsed_ms = int(m_fb.group(2))
                    driver_us = int(m_fb.group(3))
                    gpu_wait_us = int(m_fb.group(4))
                    entry: dict[str, Any] = {
                        "line": idx,
                        "frames": frames,
                        "elapsed_ms": elapsed_ms,
                        "driver_us": driver_us,
                        "gpu_wait_us": gpu_wait_us,
                        "pauses_ge90": None,
                        "fps": (1000.0 * frames / elapsed_ms)
                        if elapsed_ms > 0
                        else None,
                    }
                    fb_windows.append(entry)
                    pending_fb_window = entry
                else:
                    if pending_fb_window is not None:
                        pending_fb_window["pauses_ge90"] = int(m_fb.group(1))
                        pending_fb_window = None
            for m_fps in RE_FPS_LINE.finditer(line):
                t_s = m_fps.group(1)
                if t_s in seen_fps_ts:
                    continue
                seen_fps_ts.add(t_s)
                frames = int(m_fps.group(2))
                m_frames = int(m_fps.group(3))
                m_ms = int(m_fps.group(4))
                longest_ms = int(m_fps.group(5))
                over_20 = int(m_fps.group(6))
                over_34 = int(m_fps.group(7))
                fps_windows.append(
                    {
                        "t_s": float(t_s),
                        "frames": frames,
                        "moving_frames": m_frames,
                        "moving_ms": m_ms,
                        "moving_fps": (1000.0 * m_frames / m_ms) if m_ms > 0 else None,
                        "longest_ms": longest_ms,
                        "over_20": over_20,
                        "over_34": over_34,
                    }
                )

        if not in_kept_lines and kernel_buffer_line is None:
            for m_dp in RE_DPROF_BACKBOARDD.finditer(line):
                dprof_backboardd_lines += 1
                dprof_backboardd_samples += int(m_dp.group(1))

        for m_uc in RE_USTACKS_CHRONOD.finditer(line):
            chronod_ustacks_seen.add((int(m_uc.group(1)), int(m_uc.group(2))))
        if not chronod_ustacks_no_process and RE_USTACKS_NO_CHRONOD.search(line):
            chronod_ustacks_no_process = True

        for m in RE_WATCHDOG.finditer(line):
            requested = bool(m["request"])
            if requested != m["action"].startswith("from "):
                continue
            name = PROC_ALIAS.get(m["proc"], m["proc"])
            key = (name, int(m["pid"]))
            sources = watchdogs.setdefault(key, set())
            sources.add("request" if requested else "exit")

        for match in RE_EVENT.finditer(line):
            name = match["proc"]
            name = PROC_ALIAS.get(name, name)
            sig = 6 if match["abort"] else int(match["sig"])
            pid = int(match["pid"])
            origin = match.group(0).split(":", 1)[0]
            if name in ("SpringBoard", "backboardd"):
                if origin == "userabort":
                    ui_useraborts.add((name, pid))
                continue  # UI handled separately below
            if origin == "exec" and sig not in (4, 5, 6, 7, 8, 10, 11, 12):
                if sig == 9:
                    sigkill_seen.add((name, pid))
                continue
            events.setdefault((name, pid, sig), set()).add(origin)

        for t_s, temp_s in RE_TL.findall(line):
            t_val = int(t_s)
            temp_val = int(temp_s)
            if first_kernel_log_line is not None and first_kernel_log_line < idx and not expired:
                samples[t_val] = temp_val
            if tl_peak_tenths is None or temp_val > tl_peak_tenths:
                tl_peak_tenths = temp_val

        for cmds_s, bos_s in RE_REJECT.findall(line):
            rejections.add((int(cmds_s), int(bos_s)))

        if not gpu_submit_reject_marker and "gpu-submit-reject" in line:
            gpu_submit_reject_marker = True

        for m_exit in RE_UI_EXIT.finditer(line):
            proc, pid_s, sig_s = m_exit.groups()
            exit_key = (proc, int(pid_s), int(sig_s))
            if exit_key not in ui_seen:
                ui_seen.add(exit_key)
                ui_signal_exits.append(
                    dict(process=proc, pid=exit_key[1], signal=exit_key[2])
                )

        m_crash = RE_CRASH.search(line)
        if m_crash:
            proc, pid_s, sig_s, pc, lr = m_crash.groups()
            key = (proc, int(pid_s), int(sig_s), pc.lower(), lr.lower())
            if proc == "SpringBoard" and key not in sb_seen:
                sb_seen.add(key)
                springboard_crashes.append(
                    {
                        "process": proc,
                        "pid": int(pid_s),
                        "signal": int(sig_s),
                        "pc": pc.lower(),
                        "lr": lr.lower(),
                    }
                )
            elif proc == "backboardd" and key not in bb_seen:
                bb_seen.add(key)
                backboardd_crashes.append(
                    {
                        "process": proc,
                        "pid": int(pid_s),
                        "signal": int(sig_s),
                        "pc": pc.lower(),
                        "lr": lr.lower(),
                    }
                )

        if not nil_url and RE_NIL_URL.search(line):
            nil_url = True

        m_rf = RE_RAMFS_FAIL.search(line)
        if m_rf:
            val = int(m_rf.group(1))
            if ramfs_failures_min is None or val > ramfs_failures_min:
                ramfs_failures_min = val

        m_re = RE_RAMFS_EVENT.search(line)
        if m_re:
            kind = m_re.group(1)
            cnt = int(m_re.group(4))
            prev = ramfs_events.get(kind)
            if prev is None or cnt > prev:
                ramfs_events[kind] = cnt

        if not sqlite_full and RE_SQLITE_FULL.search(line):
            sqlite_full = True

        if not m2v_denied and RE_M2V_DENIED.search(line):
            m2v_denied = True

        if not adreno825_backboardd and RE_ADRENO_BB.search(line):
            adreno825_backboardd = True

        m_th = RE_THERMAL.search(line)
        if m_th:
            temp = float(m_th.group(1))
            if thermal_sample is None or temp > thermal_sample:
                thermal_sample = temp

        if thermal_critical_c is None:
            m_crit = RE_THERMAL_CRIT.search(line)
            if m_crit:
                thermal_critical_c = float(m_crit.group(1))

        for held_s, tot_s in RE_LIMIT.findall(line):
            held_v = int(held_s)
            tot_v = int(tot_s)
            if thermal_limit_max is None or held_v > thermal_limit_max:
                thermal_limit_max = held_v
                thermal_limit_total = tot_v

        for fl_s, un_s in RE_FB_ERR.findall(line):
            fl_v = int(fl_s)
            un_v = int(un_s)
            if fb_flush_timeouts_max is None or fl_v > fb_flush_timeouts_max:
                fb_flush_timeouts_max = fl_v
            if fb_underruns_max is None or un_v > fb_underruns_max:
                fb_underruns_max = un_v

        for pw_s in RE_POWER.findall(line):
            pw_v = int(pw_s)
            if power_presses_max is None or pw_v > power_presses_max:
                power_presses_max = pw_v

        for m_net in RE_NETWORK.finditer(line):
            if m_net.group(1) is None:
                wifi_joined = True
            elif wifi_joined is None:
                wifi_joined = False

        if not gmu_slumber and RE_GMU_SLUMBER.search(line):
            gmu_slumber = True

        if not touch_live_thp and RE_THP.search(line):
            touch_live_thp = True

        if not render_loss and RE_RENDER_LOSS.search(line):
            render_loss = True

        if flip_buffers is None:
            m_fb = RE_FLIP_BUFFERS.search(line)
            if m_fb:
                flip_buffers = int(m_fb.group(1))

        if not swap5 and RE_SWAP5.search(line):
            swap5 = True

        if not wifi_radio and RE_WIFI_RADIO.search(line):
            wifi_radio = True

    full_names: dict[tuple[str, int, int], list[tuple[str, int, int]]] = {}
    for key, sources in events.items():
        name, pid, sig = key
        if len(name) > 16 and "exec" in sources:
            full_names.setdefault((name[:16], pid, sig), []).append(key)
    for short_key, candidates in full_names.items():
        if len(candidates) == 1 and events.get(short_key) == {"hakios"}:
            events[candidates[0]].update(events.pop(short_key))

    service_crashes = [
        dict(process=n, pid=p, signal=s, sources=sorted(v))
        for (n, p, s), v in sorted(events.items())
    ]
    watchdog_events = [
        dict(process=n, pid=p, sources=sorted(v))
        for (n, p), v in sorted(watchdogs.items())
    ]
    service_sigkills = [
        dict(process=n, pid=p, signal=9) for (n, p) in sorted(sigkill_seen)
    ]

    fb_complete = [w for w in fb_windows if w["elapsed_ms"] > 0]
    fb_last6 = fb_complete[-6:]
    fb_pauses_reports = sum(1 for w in fb_windows if w["pauses_ge90"] is not None)
    fb_last6_pauses_reports = sum(
        1 for w in fb_last6 if w["pauses_ge90"] is not None
    )
    fb_last6_frames = sum(w["frames"] for w in fb_last6) if fb_last6 else None
    fb_last6_elapsed_ms = (
        sum(w["elapsed_ms"] for w in fb_last6) if fb_last6 else None
    )
    fb_windows_summary: dict[str, Any] = {
        "window_count": len(fb_windows),
        "total_frames": sum(w["frames"] for w in fb_windows) if fb_windows else None,
        "total_elapsed_ms": sum(w["elapsed_ms"] for w in fb_windows)
        if fb_windows
        else None,
        "pauses_reports": fb_pauses_reports,
        "observed_pauses_ge90": sum(
            w["pauses_ge90"] for w in fb_windows if w["pauses_ge90"] is not None
        )
        if fb_pauses_reports > 0
        else None,
        "last6_count": len(fb_last6),
        "last6_frames": fb_last6_frames,
        "last6_elapsed_ms": fb_last6_elapsed_ms,
        "last6_weighted_fps": (1000.0 * fb_last6_frames / fb_last6_elapsed_ms)
        if (fb_last6_frames is not None and fb_last6_elapsed_ms)
        else None,
        "last6_pauses_reports": fb_last6_pauses_reports,
        "last6_observed_pauses_ge90": sum(
            w["pauses_ge90"] for w in fb_last6 if w["pauses_ge90"] is not None
        )
        if fb_last6_pauses_reports > 0
        else None,
        "fb_shown_max": fb_shown_max,
    }
    fps_total_frames = sum(w["frames"] for w in fps_windows)
    fps_moving_frames = sum(w["moving_frames"] for w in fps_windows)
    fps_moving_ms = sum(w["moving_ms"] for w in fps_windows)
    fps_over_20_total = sum(w["over_20"] for w in fps_windows)
    fps_over_34_total = sum(w["over_34"] for w in fps_windows)
    fps_summary: dict[str, Any] = {
        "window_count": len(fps_windows),
        "total_frames": fps_total_frames,
        "moving_frames": fps_moving_frames,
        "moving_ms": fps_moving_ms,
        "weighted_moving_fps": (1000.0 * fps_moving_frames / fps_moving_ms)
        if fps_moving_ms > 0
        else None,
        "longest_ms_max": max((w["longest_ms"] for w in fps_windows), default=None),
        "over_20_total": fps_over_20_total,
        "over_34_total": fps_over_34_total,
        "over_20_ratio": (fps_over_20_total / fps_moving_frames)
        if fps_moving_frames > 0
        else None,
        "over_34_ratio": (fps_over_34_total / fps_moving_frames)
        if fps_moving_frames > 0
        else None,
    }
    ui_covered = (
        {(c["process"], c["pid"]) for c in springboard_crashes}
        | {(c["process"], c["pid"]) for c in backboardd_crashes}
        | {(e["process"], e["pid"]) for e in ui_signal_exits}
    )
    ui_orphan_useraborts = [
        dict(process=n, pid=p, signal=6)
        for (n, p) in sorted(ui_useraborts - ui_covered)
    ]
    gpu_submit_rejections = [
        dict(command_buffers=c, buffers=b) for (c, b) in sorted(rejections)
    ]
    tl_samples_count = len(samples)
    tl_duration_us = (
        max(samples) - min(samples) if tl_samples_count >= 2 else None
    )

    warnings: list[str] = []
    if "primary" in ramfs_events:
        warnings.append(
            f"ramfs primary alloc error observed (max count={ramfs_events['primary']})"
        )

    strict_failures = evaluate_strict(
        timer_sec=timer_sec,
        expired=expired,
        end_marker=end_marker,
        live_snapshot=live_snapshot,
        panic=panic,
        springboard_crashes=springboard_crashes,
        backboardd_crashes=backboardd_crashes,
        ui_signal_exits=ui_signal_exits,
        ui_orphan_useraborts=ui_orphan_useraborts,
        service_crashes=service_crashes,
        watchdog_events=watchdog_events,
        gpu_submit_rejections=gpu_submit_rejections,
        gpu_submit_reject_marker=gpu_submit_reject_marker,
        nil_url=nil_url,
        ramfs_failures_min=ramfs_failures_min,
        ramfs_events=ramfs_events,
        sqlite_full=sqlite_full,
        m2v_denied=m2v_denied,
        adreno825_backboardd=adreno825_backboardd,
        thermal_sample=thermal_sample,
        swap5=swap5,
    )

    return {
        "file": label,
        "timer_sec": timer_sec,
        "cmdline_timer_sec": cmdline_timer_sec,
        "expired": expired,
        "end_marker": end_marker,
        "live_snapshot": live_snapshot,
        "panic": panic,
        "springboard_crashes": springboard_crashes,
        "backboardd_crashes": backboardd_crashes,
        "ui_signal_exits": ui_signal_exits,
        "ui_orphan_useraborts": ui_orphan_useraborts,
        "service_crashes": service_crashes,
        "watchdog_events": watchdog_events,
        "service_sigkills": service_sigkills,
        "fb_windows": fb_windows,
        "fb_windows_summary": fb_windows_summary,
        "fps_windows": fps_windows,
        "fps_summary": fps_summary,
        "dprof_backboardd_lines": dprof_backboardd_lines,
        "dprof_backboardd_samples": dprof_backboardd_samples,
        "chronod_ustacks_headers": len(chronod_ustacks_seen),
        "chronod_ustacks_no_process": chronod_ustacks_no_process,
        "gpu_submit_rejections": gpu_submit_rejections,
        "gpu_submit_reject_marker": gpu_submit_reject_marker,
        "nil_url": nil_url,
        "ramfs_failures_min": ramfs_failures_min,
        "ramfs_events": ramfs_events,
        "sqlite_full": sqlite_full,
        "m2v_denied": m2v_denied,
        "adreno825_backboardd": adreno825_backboardd,
        "thermal_sample": thermal_sample,
        "thermal_critical_c": thermal_critical_c,
        "thermal_limit_max": thermal_limit_max,
        "thermal_limit_total": thermal_limit_total,
        "tl_samples_count": tl_samples_count,
        "tl_duration_us": tl_duration_us,
        "tl_peak_tenths": tl_peak_tenths,
        "fb_flush_timeouts_max": fb_flush_timeouts_max,
        "fb_underruns_max": fb_underruns_max,
        "flip_buffers": flip_buffers,
        "swap5": swap5,
        "gmu_slumber": gmu_slumber,
        "touch_live_thp": touch_live_thp,
        "render_loss": render_loss,
        "power_presses_max": power_presses_max,
        "wifi_radio": wifi_radio,
        "wifi_joined": wifi_joined,
        "run_count": run_count,
        "markers": {
            "run": first_run_line,
            "cmdline": cmdline_line,
            "kernel_log": first_kernel_log_line,
            "expired": expired_line,
            "kernel_buffer": kernel_buffer_line,
            "end": end_line,
        },
        "cmdline_tokens": sorted(cmdline_tokens),
        "warnings": warnings,
        "strict_ok": len(strict_failures) == 0,
        "strict_failures": strict_failures,
    }


def evaluate_strict(
    *,
    timer_sec: int | None,
    expired: bool,
    end_marker: bool,
    live_snapshot: bool,
    panic: bool,
    springboard_crashes: list[dict[str, Any]],
    backboardd_crashes: list[dict[str, Any]],
    ui_signal_exits: list[dict[str, Any]],
    ui_orphan_useraborts: list[dict[str, Any]] | None = None,
    service_crashes: list[dict[str, Any]] | None = None,
    watchdog_events: list[dict[str, Any]] | None = None,
    gpu_submit_rejections: list[dict[str, Any]] | None = None,
    gpu_submit_reject_marker: bool = False,
    nil_url: bool,
    ramfs_failures_min: int | None,
    ramfs_events: dict[str, int],
    sqlite_full: bool,
    m2v_denied: bool,
    adreno825_backboardd: bool,
    thermal_sample: float | None,
    swap5: bool,
) -> list[str]:
    reasons: list[str] = []
    if ui_signal_exits:
        reasons.append(f"ui_signal_exits={len(ui_signal_exits)}")
    if ui_orphan_useraborts:
        reasons.append(f"ui_useraborts={len(ui_orphan_useraborts)}")
    if service_crashes:
        reasons.append(f"service_crashes={len(service_crashes)}")
    if watchdog_events:
        reasons.append(f"watchdog_events={len(watchdog_events)}")
    if gpu_submit_rejections or gpu_submit_reject_marker:
        reasons.append("gpu_submit_rejected")
    if live_snapshot:
        reasons.append("live_snapshot")
    if panic:
        reasons.append("panic")
    if springboard_crashes:
        reasons.append(f"springboard_crashes={len(springboard_crashes)}")
    if backboardd_crashes:
        reasons.append(f"backboardd_crashes={len(backboardd_crashes)}")
    if nil_url:
        reasons.append("nil_url")
    if ramfs_failures_min is not None and ramfs_failures_min > 0:
        reasons.append(f"ramfs_failures_min={ramfs_failures_min}")
    for kind in sorted(ramfs_events):
        if kind in RAMFS_HARD_FAILURE_KINDS and ramfs_events[kind] > 0:
            reasons.append(f"ramfs_event:{kind}={ramfs_events[kind]}")
    if sqlite_full:
        reasons.append("sqlite_full")
    if m2v_denied:
        reasons.append("m2v_denied")
    if timer_sec is None:
        reasons.append("missing_timer_sec")
    if not expired:
        reasons.append("not_expired")
    if not end_marker:
        reasons.append("missing_end_marker")
    if not adreno825_backboardd:
        reasons.append("missing_adreno825_backboardd")
    if thermal_sample is None:
        reasons.append("missing_thermal_sample")
    if not swap5:
        reasons.append("missing_swap5")
    return reasons


def evaluate_p0_extra(record: dict[str, Any]) -> list[str]:
    reasons: list[str] = []
    run_count = record.get("run_count", 0)
    if run_count != 1:
        reasons.append(f"run_count={run_count}")

    cmdline_timer_sec = record.get("cmdline_timer_sec")
    if cmdline_timer_sec is None:
        reasons.append("missing_cmdline_timer_sec")
    elif cmdline_timer_sec < 180:
        reasons.append(f"timer_sec_lt_180={cmdline_timer_sec}")

    markers = record.get("markers", {})
    run_l = markers.get("run")
    cmd_l = markers.get("cmdline")
    klog_l = markers.get("kernel_log")
    exp_l = markers.get("expired")
    kbuf_l = markers.get("kernel_buffer")
    end_l = markers.get("end")
    if cmd_l is None:
        reasons.append("missing_cmdline")
    if klog_l is None:
        reasons.append("missing_kernel_log_marker")
    if kbuf_l is None:
        reasons.append("missing_kernel_buffer_marker")
    if all(x is not None for x in (run_l, cmd_l, klog_l, exp_l, kbuf_l, end_l)):
        if not (run_l < cmd_l < klog_l < exp_l < kbuf_l < end_l):
            reasons.append("invalid_marker_order")

    tokens = set(record.get("cmdline_tokens", []))
    if cmd_l is not None:
        for tok in P0_REQUIRED_CMDLINE_TOKENS:
            if tok not in tokens:
                reasons.append(f"missing_cmdline_token:{tok}")
        if not any(tok in tokens for tok in P0_ALLOWED_FB_HZ_TOKENS):
            reasons.append("missing_cmdline_token:fb_hz=60|120")

    if cmdline_timer_sec is not None:
        tl_cnt = record.get("tl_samples_count", 0)
        tl_dur = record.get("tl_duration_us")
        if tl_cnt < 2 or tl_dur is None:
            reasons.append("insufficient_tl_samples")
        elif tl_dur < (cmdline_timer_sec - 3) * 1_000_000:
            reasons.append(f"tl_duration_short={tl_dur}")

    if cmdline_timer_sec is not None and cmdline_timer_sec >= 180:
        fb = record.get("fb_windows_summary") or {}
        frames = sum(
            w["frames"]
            for w in record.get("fb_windows", [])
            if w["elapsed_ms"] > 0
        )
        if max(frames, fb.get("fb_shown_max") or 0) <= 5:
            reasons.append("insufficient_fb_progress")

    if not record.get("gmu_slumber"):
        reasons.append("missing_gmu_slumber")
    if not record.get("touch_live_thp"):
        reasons.append("missing_touch_live_thp")
    if record.get("flip_buffers") != 3:
        reasons.append(f"flip_buffers={record.get('flip_buffers')}")
    if record.get("render_loss"):
        reasons.append("render_loss")

    fl_max = record.get("fb_flush_timeouts_max")
    un_max = record.get("fb_underruns_max")
    if fl_max is None or un_max is None:
        reasons.append("missing_fb_stats")
    else:
        if fl_max > 0:
            reasons.append(f"fb_flush_timeouts={fl_max}")
        if un_max > 0:
            reasons.append(f"fb_underruns={un_max}")

    crit = record.get("thermal_critical_c")
    if crit is None:
        reasons.append("missing_thermal_critical")
    else:
        t_samp = record.get("thermal_sample")
        tl_peak = record.get("tl_peak_tenths")
        if (t_samp is not None and t_samp >= crit) or (
            tl_peak is not None and tl_peak >= crit * 10
        ):
            reasons.append("thermal_critical_reached")

    return reasons


def apply_p0_checks(record: dict[str, Any]) -> dict[str, Any]:
    extra = evaluate_p0_extra(record)
    if extra:
        merged = list(record["strict_failures"])
        for r in extra:
            if r not in merged:
                merged.append(r)
        record["strict_failures"] = merged
    record["strict_ok"] = len(record["strict_failures"]) == 0
    return record


def parse_log_file(path: Path) -> dict[str, Any]:
    with path.open("r", encoding="utf-8", errors="replace") as fh:
        lines = fh.readlines()
    return parse_log_lines(lines, str(path))


def format_text(record: dict[str, Any]) -> str:
    status = "PASS" if record["strict_ok"] else "FAIL"
    bb_exits = [
        e for e in record["ui_signal_exits"] if e["process"] == "backboardd"
    ]
    sb_exits = [
        e for e in record["ui_signal_exits"] if e["process"] == "SpringBoard"
    ]
    exit_details = ", ".join(
        f"{e['process']}[{e['pid']}]/{e['signal']}"
        for e in record["ui_signal_exits"]
    )
    ui_exits_line = (
        f"  ui_signal_exits: backboardd={len(bb_exits)} SpringBoard={len(sb_exits)}"
    )
    if exit_details:
        ui_exits_line += f" ({exit_details})"
    svc_crashes = record.get("service_crashes", [])
    svc_details = ", ".join(
        f"{e['process']}[{e['pid']}]/{e['signal']}" for e in svc_crashes
    )
    svc_line = f"  service_crashes: total={len(svc_crashes)}"
    if svc_details:
        svc_line += f" ({svc_details})"
    wd_events = record.get("watchdog_events", [])
    wd_confirmed = sum(1 for e in wd_events if "exit" in e.get("sources", []))
    wd_details = ", ".join(
        f"{e['process']}[{e['pid']}]({'+'.join(e.get('sources', []))})"
        for e in wd_events
    )
    wd_line = f"  watchdog_events: total={len(wd_events)} exit_confirmed={wd_confirmed}"
    if wd_details:
        wd_line += f" ({wd_details})"
    fb_sum = record.get("fb_windows_summary") or {}
    fb_w_cnt = fb_sum.get("window_count", 0)
    fb_shown_max = fb_sum.get("fb_shown_max")
    if fb_w_cnt:
        l6_fps = fb_sum.get("last6_weighted_fps")
        l6_fps_s = f"{l6_fps:.2f}" if l6_fps is not None else "n/a"
        l6_pauses = fb_sum.get("last6_observed_pauses_ge90")
        l6_pauses_s = (
            f"{l6_pauses} (in {fb_sum.get('last6_pauses_reports', 0)}/{fb_sum.get('last6_count', 0)} reports)"
            if l6_pauses is not None
            else "n/a"
        )
        fb_line = (
            f"  fb_windows: count={fb_w_cnt} total={fb_sum.get('total_frames')}f/{fb_sum.get('total_elapsed_ms')}ms "
            f"pauses_reports={fb_sum.get('pauses_reports')}/{fb_w_cnt} observed_pauses={fb_sum.get('observed_pauses_ge90')} "
            f"last{fb_sum.get('last6_count', 0)}={fb_sum.get('last6_frames')}f/{fb_sum.get('last6_elapsed_ms')}ms "
            f"weighted_fps={l6_fps_s} last_pauses={l6_pauses_s} fb_shown_max={fb_shown_max}"
        )
    else:
        fb_line = f"  fb_windows: none fb_shown_max={fb_shown_max}"
    fps_sum = record.get("fps_summary") or {}
    fps_w_cnt = fps_sum.get("window_count", 0)
    w_fps = fps_sum.get("weighted_moving_fps")
    w_fps_s = f"{w_fps:.2f}" if w_fps is not None else "n/a"
    if fps_w_cnt:
        o20_r = fps_sum.get("over_20_ratio")
        o34_r = fps_sum.get("over_34_ratio")
        o20_s = f"{o20_r:.3f}" if o20_r is not None else "n/a"
        o34_s = f"{o34_r:.3f}" if o34_r is not None else "n/a"
        fps_line = (
            f"  fps: windows={fps_w_cnt} frames={fps_sum.get('total_frames')} "
            f"moving={fps_sum.get('moving_frames')}f/{fps_sum.get('moving_ms')}ms "
            f"weighted_moving_fps={w_fps_s} longest_ms_max={fps_sum.get('longest_ms_max')} "
            f"over_20={fps_sum.get('over_20_total')}({o20_s}) "
            f"over_34={fps_sum.get('over_34_total')}({o34_s})"
        )
    else:
        fps_line = f"  fps: windows=0 weighted_moving_fps={w_fps_s}"
    rejects = record.get("gpu_submit_rejections", [])
    reject_details = ", ".join(
        f"{r['command_buffers']}/{r['buffers']}" for r in rejects
    )
    parts = [
        f"{record['file']}: {status}",
        f"  timer_sec={record['timer_sec']} expired={record['expired']} end_marker={record['end_marker']} live_snapshot={record['live_snapshot']} panic={record['panic']}",
        f"  crashes: SpringBoard={len(record['springboard_crashes'])} backboardd={len(record['backboardd_crashes'])} nil_url={record['nil_url']}",
        ui_exits_line,
        svc_line,
        wd_line,
        fb_line,
        fps_line,
        f"  ramfs: failures_min={record['ramfs_failures_min']} events={record['ramfs_events']} sqlite_full={record['sqlite_full']} m2v_denied={record['m2v_denied']}",
        f"  hw: adreno825_backboardd={record['adreno825_backboardd']} thermal_sample={record['thermal_sample']} tl_peak_tenths={record.get('tl_peak_tenths')} limit={record.get('thermal_limit_max')}/{record.get('thermal_limit_total')} flip_buffers={record['flip_buffers']} swap5={record['swap5']} gmu_slumber={record.get('gmu_slumber')} touch_thp={record.get('touch_live_thp')} fb_err={record.get('fb_flush_timeouts_max')}/{record.get('fb_underruns_max')} power={record.get('power_presses_max')} wifi_radio={record['wifi_radio']} wifi_joined={record.get('wifi_joined')}",
    ]
    dprof_lines = record.get("dprof_backboardd_lines", 0)
    if dprof_lines:
        parts.append(
            f"  dprof_backboardd: lines={dprof_lines} samples={record.get('dprof_backboardd_samples', 0)}"
        )
    chronod_hdrs = record.get("chronod_ustacks_headers", 0)
    chronod_missing = record.get("chronod_ustacks_no_process", False)
    if chronod_hdrs or chronod_missing:
        parts.append(
            f"  chronod_ustacks: unique_headers={chronod_hdrs} no_process={chronod_missing}"
        )
    if "insufficient_fb_progress" in record.get("strict_failures", []):
        parts.append(
            "  fb_progress: insufficient (<=5 frames after initial swap 1-5; no further frame progress confirmed)"
        )
    if reject_details:
        parts.append(f"  gpu_submit_rejections: {reject_details}")
    for w in record["warnings"]:
        parts.append(f"  WARN: {w}")
    if record["strict_failures"]:
        parts.append(f"  strict_failures: {', '.join(record['strict_failures'])}")
    return "\n".join(parts)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Analyze Darwin 27.2 Onyx boot logs."
    )
    parser.add_argument("logs", nargs="+", help="One or more log file paths")
    parser.add_argument(
        "--json", action="store_true", help="Output JSON array of records"
    )
    parser.add_argument(
        "--strict",
        action="store_true",
        help="Return non-zero exit code if any log fails strict checks",
    )
    parser.add_argument(
        "--p0",
        action="store_true",
        help="Apply Onyx P0 profile checks (implies --strict)",
    )
    args = parser.parse_args(argv)

    records = [parse_log_file(Path(p)) for p in args.logs]
    if args.p0:
        records = [apply_p0_checks(rec) for rec in records]

    if args.json:
        print(json.dumps(records, indent=2))
    else:
        for rec in records:
            print(format_text(rec))

    if (args.strict or args.p0) and any(not rec["strict_ok"] for rec in records):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
