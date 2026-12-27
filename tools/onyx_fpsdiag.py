#!/usr/bin/env python3
"""Automated 6-layer FPS diagnostic log analyzer (per FPSDIAG.md).

Parses a session log from final_build/logs/session-*.txt across all 6 layers:
  [1] MiniIOMobileFramebuffer (frames, driver_us, waitGPU, late swaps, dsids, direct, smmu, frame-to-frame)
  [2] hakios: frame_timing (per, begin, enc, fin, tot, idle, max enc/fin/idle)
  [3] metal2vulkan: timing / xray / phase_prof (sub, enc_run, us/draw, drain, wsched, wcomp, prof, xray)
  [4] turnip: rp_mode (gmem, sysmem, ld, ubwc, ib_m)
  [5] HakiosGPU (GPU work, CB/sub, cache flush [s/cS/cL/o], spare >4M miss), adreno: gov, thermal
  [6] onyx-touch (reads, polls, crc_bad, hdr_bad, spi_us, moves > 13ms)
"""

from __future__ import annotations

import argparse
import json
import re
import statistics
import sys
from pathlib import Path
from typing import Any


def _stats(vals: list[float]) -> dict[str, float] | None:
    if not vals:
        return None
    return {
        "n": len(vals),
        "avg": round(sum(vals) / len(vals), 2),
        "med": round(statistics.median(vals), 2),
        "min": round(min(vals), 2),
        "max": round(max(vals), 2),
    }


RE_FB = re.compile(
    r"MiniIOMobileFramebuffer:\s+(\d+)\s+frames in\s+(\d+)\s+ms\s+\((\d+)\s+a second\),\s+"
    r"(\d+)\s+us each in the driver,\s+after\s+(\d+)\s+us waiting for the GPU"
    r"(?:.*?(\d+)\s+swaps came a refresh late themselves"
    r"(?:\s+\(direct=(\d+),\s+dsids=(\d+),\s+same=(\d+),\s+smmu=(\d+)/(\d+)\))?)?"
)

RE_FB_DIST = re.compile(
    r"MiniIOMobileFramebuffer:\s+from one frame to the next:\s+"
    r"(\d+)\s+times under 10 ms,\s+(\d+)\s+under 18,\s+(\d+)\s+under 26,\s+(\d+)\s+under 35,\s+"
    r"(\d+)\s+longer\s+\(the longest\s+(\d+)\s+ms\);\s+half under\s+(\d+)\s+ms,\s+"
    r"95 in 100 under\s+(\d+)\s+ms;\s+(\d+)\s+pauses"
)

RE_FT = re.compile(
    r"hakios:\s+frame_timing\s+\((\d+)\s+f\):\s+"
    r"per=(\d+)\s+begin=(\d+)\s+enc=(\d+)\s+fin=(\d+)\s+ren=(\d+)/(\d+)\s+idle=(\d+)\s+us\s+"
    r"\(max enc=(\d+)\s+fin=(\d+)\s+ren=(\d+)\s+idle=(\d+)\)"
)

RE_M2V_TIMING = re.compile(
    r"metal2vulkan:\s+timing\s+sub=(\d+)\(avg=(\d+)us\)\s+"
    r"enc_run=(\d+)ms/(\d+)\s+drain=(\d+)\((\d+)us\)\s+"
    r"wsched=(\d+)\((\d+)us\)\s+wcomp=(\d+)\((\d+)us\)\s+"
    r"rp=(\d+)\s+drw=(\d+)\(([0-9.]+)us/d\)\s+pipe=(\d+)\s+blit=(\d+)\s+disp=(\d+)"
    r"(?:\s+prof\[qwait=(\d+)ms\s+cpu=(\d+)ms\s+wall=(\d+)ms\])?"
)

RE_M2V_XRAY = re.compile(r"metal2vulkan:\s+xray\s+(.*)")

RE_TURNIP = re.compile(
    r"turnip:\s+rp_mode\s+total=(\d+)\s+gmem=(\d+)\(ld=(\d+)\[c=(\d+)\(d1=(\d+),d3=(\d+),sub=(\d+)\),ds=(\d+)\],"
    r"st=(\d+),ud=(\d+)\)\s+sysmem_auto=(\d+)\(small=(\d+),bw=(\d+)\)\s+sysmem_fb=(\d+)\s+sysmem_dis=(\d+)\s+"
    r"avg_area=(\d+)\s+avg_draws=([0-9.]+)\s+overdraw=([0-9.]+)\s+full=(\d+)\s+"
    r"ubwc=(\d+)/(\d+)/lin=(\d+)\s+ib_m=(\d+)/(\d+)"
)

RE_GPU = re.compile(
    r"HakiosGPU:\s+(\d+)\s+submissions in\s+(\d+)\s+ms:\s+(\d+)\s+command buffers and\s+(\d+)\s+buffers named,\s+"
    r"(\d+)\s+KB\s+(?:\[s:(\d+)\s+cS:(\d+)\s+cL:(\d+)\s+o:(\d+)\]\s+)?out of the cache in\s+(\d+)\s+us a submission;\s+"
    r"the GPU worked\s+(\d+)\s+us on each of\s+(\d+).*?;\s+(\d+)\s+waits of\s+(\d+)\s+us,\s+(\d+)\s+over before they began"
)

RE_GOV = re.compile(
    r"adreno:\s+gov:\s+(\d+)s\s+worked\s+(\d+)ms\s+votes=(\d+)\s+frame_up=(\d+)\((\d+)us\)\s+cap=OPP(\d+)\s+MHz:ms\s*(.*)"
)

RE_THERMAL_HOT = re.compile(
    r"thermal:\s+(?:(\d+)\s+of\s+(\d+)\s+sensors read;\s+)?hottest sensor(?:\s+\d+\s+at)?\s+([0-9.]+)\s+C"
)
RE_THERMAL_STEP = re.compile(r"thermal:\s+([0-9.]+)\s+C:\s+held back\s+(\d+)\s+of\s+(\d+)")
RE_TL_H = re.compile(r"tl:\s+h\s+at\s+\d+\s+hottest\s+(\d+)\s+sensor\s+(\d+)")

RE_TOUCH = re.compile(
    r"onyx-touch:\s+(\d+)\s+reads in\s+(\d+)\s+polls,\s+(\d+)\s+pts,\s+irq=(\d+)\s+"
    r"\(ok=(\d+)\s+same=(\d+)(?:\s+win=(\d+))?\s+crc_bad=(\d+)\s+hdr_bad=(\d+)\s+max_v=(-?\d+)"
    r"(?:\s+spi=(\d+)us)?(?:\s+moves_slow=(\d+)/(\d+))?\s+seq=(0x[0-9a-fA-F]+|\d+)\)"
)


def parse_fpsdiag_log(lines: list[str], min_active_frames: int = 100) -> dict[str, Any]:
    fb_all: list[dict[str, Any]] = []
    fb_dist: list[dict[str, Any]] = []
    ft_all: list[dict[str, Any]] = []
    m2v_all: list[dict[str, Any]] = []
    xray_totals: dict[str, int] = {}
    turnip_last: dict[str, Any] | None = None
    gpu_all: list[dict[str, Any]] = []
    gov_all: list[dict[str, Any]] = []
    thermal_temps: list[float] = []
    thermal_sensors_last: tuple[int, int] | None = None
    thermal_max_step = 0
    thermal_max_of = 0
    touch_all: list[dict[str, Any]] = []

    guards = {
        "panic": 0,
        "gpu_hang": 0,
        "smmu_fault": 0,
        "thermal_stop": 0,
        "gpu_zone": 0,
        "wcomp": 0,
        "spare_miss_4m": 0,
        "crc_bad": 0,
        "fb_underruns": 0,
        "over_before": 0,
    }

    for raw in lines:
        line = raw.strip()
        if not line:
            continue

        # Stop-conditions / guardrails
        if "PANIC:" in line or "panic(cpu" in line:
            guards["panic"] += 1
        if "the core has stopped answering" in line or "HakiosGPU: no answer" in line or "GPU HANG" in line:
            guards["gpu_hang"] += 1
        if "dd_smmu:" in line and "faulted" in line:
            guards["smmu_fault"] += 1
        if "thermal: GPU zone" in line:
            guards["gpu_zone"] += 1
        if "HakiosGPU: spare >4M miss" in line:
            guards["spare_miss_4m"] += 1
        m_u = re.search(r"(\d+)\s+underruns", line)
        if m_u:
            guards["fb_underruns"] += int(m_u.group(1))

        # Layer 1: MiniIOMobileFramebuffer
        m = RE_FB.search(line)
        if m:
            frames = int(m.group(1))
            ms = int(m.group(2))
            fps = int(m.group(3))
            drv_us = int(m.group(4))
            wait_gpu_us = int(m.group(5))
            late = int(m.group(6)) if m.group(6) is not None else 0
            rec: dict[str, Any] = {
                "frames": frames,
                "ms": ms,
                "fps": fps,
                "drv_us": drv_us,
                "wait_gpu_us": wait_gpu_us,
                "late_swaps": late,
                "late_pct": round(100.0 * late / frames, 2) if frames else 0.0,
            }
            if m.group(7) is not None:
                rec["direct"] = int(m.group(7))
                rec["dsids"] = int(m.group(8))
                rec["same"] = int(m.group(9))
                rec["smmu_on"] = int(m.group(10))
                rec["smmu_faults"] = int(m.group(11))
                guards["smmu_fault"] += rec["smmu_faults"]
            fb_all.append(rec)
            continue

        m = RE_FB_DIST.search(line)
        if m:
            u10, u18, u26, u35, longer = (int(m.group(i)) for i in range(1, 6))
            tot = u10 + u18 + u26 + u35 + longer
            fb_dist.append({
                "total": tot,
                "pct_u10": round(100.0 * u10 / tot, 2) if tot else 0.0,
                "pct_u18": round(100.0 * (u10 + u18) / tot, 2) if tot else 0.0,
                "ge35": longer,
                "longest_ms": int(m.group(6)),
                "p50_ms": int(m.group(7)),
                "p95_ms": int(m.group(8)),
                "pauses": int(m.group(9)),
            })
            continue

        # Layer 2: frame_timing
        m = RE_FT.search(line)
        if m:
            f = int(m.group(1))
            per = int(m.group(2))
            beg = int(m.group(3))
            enc = int(m.group(4))
            fin = int(m.group(5))
            idle = int(m.group(8))
            ft_all.append({
                "frames": f,
                "per_us": per,
                "fps": round(1_000_000.0 / per, 2) if per else 0.0,
                "begin_us": beg,
                "enc_us": enc,
                "fin_us": fin,
                "tot_us": beg + enc + fin,
                "idle_us": idle,
                "max_enc_us": int(m.group(9)),
                "max_fin_us": int(m.group(10)),
                "max_idle_us": int(m.group(12)),
            })
            continue

        # Layer 3: metal2vulkan timing & xray
        m = RE_M2V_TIMING.search(line)
        if m:
            wcomp = int(m.group(9))
            guards["wcomp"] += wcomp
            rec = {
                "sub": int(m.group(1)),
                "sub_avg_us": int(m.group(2)),
                "enc_run_ms": int(m.group(3)),
                "enc_batches": int(m.group(4)),
                "drain": int(m.group(5)),
                "drain_us": int(m.group(6)),
                "wsched": int(m.group(7)),
                "wsched_us": int(m.group(8)),
                "wcomp": wcomp,
                "wcomp_us": int(m.group(10)),
                "rp": int(m.group(11)),
                "drw": int(m.group(12)),
                "us_per_draw": float(m.group(13)),
                "pipe": int(m.group(14)),
                "blit": int(m.group(15)),
                "disp": int(m.group(16)),
            }
            if m.group(17) is not None:
                rec["prof_qwait_ms"] = int(m.group(17))
                rec["prof_cpu_ms"] = int(m.group(18))
                rec["prof_wall_ms"] = int(m.group(19))
            m2v_all.append(rec)
            continue

        m = RE_M2V_XRAY.search(line)
        if m:
            for kv in re.finditer(r"([a-zA-Z0-9_]+)=(\d+)(?:/(\d+))?", m.group(1)):
                k = kv.group(1)
                xray_totals[k] = xray_totals.get(k, 0) + int(kv.group(2))
                if kv.group(3) is not None:
                    xray_totals[f"{k}_ref"] = xray_totals.get(f"{k}_ref", 0) + int(kv.group(3))
            continue

        # Layer 4: turnip rp_mode
        m = RE_TURNIP.search(line)
        if m:
            tot = int(m.group(1))
            gmem = int(m.group(2))
            ld = int(m.group(3))
            ib_m = int(m.group(23))
            ib_in = int(m.group(24))
            turnip_last = {
                "total": tot,
                "gmem": gmem,
                "gmem_pct": round(100.0 * gmem / tot, 2) if tot else 0.0,
                "ld": ld,
                "ld_d1": int(m.group(5)),
                "ld_d3": int(m.group(6)),
                "sysmem_auto": int(m.group(11)),
                "sysmem_fb": int(m.group(14)),
                "avg_area": int(m.group(16)),
                "avg_draws": float(m.group(17)),
                "overdraw": float(m.group(18)),
                "ubwc_yes": int(m.group(20)),
                "ubwc_no": int(m.group(21)),
                "ubwc_lin": int(m.group(22)),
                "ib_merged": ib_m,
                "ib_in": ib_in,
                "ib_merge_pct": round(100.0 * ib_m / ib_in, 2) if ib_in else 0.0,
            }
            continue

        # Layer 5: HakiosGPU, adreno: gov, thermal
        m = RE_GPU.search(line)
        if m:
            subs = int(m.group(1))
            cbs = int(m.group(3))
            over = int(m.group(15))
            guards["over_before"] += over
            rec = {
                "subs": subs,
                "cbs": cbs,
                "cb_per_sub": round(cbs / subs, 2) if subs else 0.0,
                "flush_kb": int(m.group(5)),
                "flush_us": int(m.group(10)),
                "gpu_work_us": int(m.group(11)),
                "timed": int(m.group(12)),
                "waits": int(m.group(13)),
                "wait_us": int(m.group(14)),
                "over_before": over,
            }
            if m.group(6) is not None:
                rec["flush_surf_kb"] = int(m.group(6))
                rec["flush_cli_s_kb"] = int(m.group(7))
                rec["flush_cli_l_kb"] = int(m.group(8))
                rec["flush_other_kb"] = int(m.group(9))
            gpu_all.append(rec)
            continue

        m = RE_GOV.search(line)
        if m:
            gov_all.append({
                "sec": int(m.group(1)),
                "worked_ms": int(m.group(2)),
                "votes": int(m.group(3)),
                "cap_opp": int(m.group(6)),
                "mhz_ms": m.group(7).strip(),
            })
            continue

        m = RE_THERMAL_HOT.search(line)
        if m:
            if m.group(1) is not None:
                thermal_sensors_last = (int(m.group(1)), int(m.group(2)))
            thermal_temps.append(float(m.group(3)))
            continue

        m = RE_TL_H.search(line)
        if m:
            thermal_temps.append(int(m.group(1)) / 10.0)
            continue

        m = RE_THERMAL_STEP.search(line)
        if m:
            step = int(m.group(2))
            of = int(m.group(3))
            if step > thermal_max_step:
                thermal_max_step = step
                thermal_max_of = of
            continue

        # Layer 6: onyx-touch
        m = RE_TOUCH.search(line)
        if m:
            crc_bad = int(m.group(8))
            guards["crc_bad"] = max(guards["crc_bad"], crc_bad)
            mslow = int(m.group(12)) if m.group(12) is not None else 0
            mtot = int(m.group(13)) if m.group(13) is not None else 0
            touch_all.append({
                "reads": int(m.group(1)),
                "polls": int(m.group(2)),
                "pts": int(m.group(3)),
                "ok": int(m.group(5)),
                "same": int(m.group(6)),
                "win": int(m.group(7)) if m.group(7) is not None else None,
                "crc_bad": crc_bad,
                "hdr_bad": int(m.group(9)),
                "spi_us": int(m.group(11)) if m.group(11) is not None else None,
                "moves_slow": mslow,
                "moves_total": mtot,
                "moves_slow_pct": round(100.0 * mslow / mtot, 2) if mtot else 0.0,
            })

    # Filter active windows (fallback to all windows if none reach threshold)
    fb_act = [x for x in fb_all if x["frames"] >= min_active_frames] or fb_all
    ft_act = [x for x in ft_all if x["frames"] >= min_active_frames] or ft_all
    m2v_act = [x for x in m2v_all if x["enc_run_ms"] >= 500 or x["sub"] >= 100] or m2v_all
    gpu_act = [x for x in gpu_all if x["subs"] >= 100] or gpu_all

    fb_summary = {
        "windows_total": len(fb_all),
        "windows_active": len(fb_act),
        "fps": _stats([x["fps"] for x in fb_act]),
        "drv_us": _stats([x["drv_us"] for x in fb_act]),
        "wait_gpu_us": _stats([x["wait_gpu_us"] for x in fb_act]),
        "late_pct": _stats([x["late_pct"] for x in fb_act]),
        "dsids_max": max((x["dsids"] for x in fb_act if "dsids" in x), default=None),
        "direct_ratio_pct": (
            round(100.0 * sum(x["direct"] for x in fb_act if "direct" in x) /
                  max(1, sum(x["frames"] for x in fb_act if "direct" in x)), 2)
            if any("direct" in x for x in fb_act) else None
        ),
        "pct_u10": _stats([x["pct_u10"] for x in fb_dist if x["total"] >= 50] or [x["pct_u10"] for x in fb_dist]),
        "pct_u18": _stats([x["pct_u18"] for x in fb_dist if x["total"] >= 50] or [x["pct_u18"] for x in fb_dist]),
        "p95_ms": _stats([x["p95_ms"] for x in fb_dist if x["total"] >= 50] or [x["p95_ms"] for x in fb_dist]),
        "longest_ms_max": max((x["longest_ms"] for x in fb_dist), default=None),
        "ge35_total": sum(x["ge35"] for x in fb_dist),
    }

    ft_summary = {
        "windows_total": len(ft_all),
        "windows_active": len(ft_act),
        "fps": _stats([x["fps"] for x in ft_act]),
        "per_us": _stats([x["per_us"] for x in ft_act]),
        "begin_us": _stats([x["begin_us"] for x in ft_act]),
        "enc_us": _stats([x["enc_us"] for x in ft_act]),
        "fin_us": _stats([x["fin_us"] for x in ft_act]),
        "tot_us": _stats([x["tot_us"] for x in ft_act]),
        "idle_us": _stats([x["idle_us"] for x in ft_act]),
        "max_enc_us": max((x["max_enc_us"] for x in ft_act), default=None),
        "max_fin_us": max((x["max_fin_us"] for x in ft_act), default=None),
    }

    m2v_summary = {
        "windows_total": len(m2v_all),
        "windows_active": len(m2v_act),
        "enc_run_ms": _stats([x["enc_run_ms"] for x in m2v_act]),
        "us_per_draw": _stats([x["us_per_draw"] for x in m2v_act if x["drw"] > 0]),
        "sub_avg_us": _stats([x["sub_avg_us"] for x in m2v_act]),
        "drain_us": _stats([x["drain_us"] for x in m2v_act if x["drain"] > 0]),
        "wsched_us": _stats([x["wsched_us"] for x in m2v_act if x["wsched"] > 0]),
        "wcomp_total": sum(x["wcomp"] for x in m2v_all),
        "phase_prof": {
            "qwait_ms": _stats([x["prof_qwait_ms"] for x in m2v_act if "prof_qwait_ms" in x]),
            "cpu_ms": _stats([x["prof_cpu_ms"] for x in m2v_act if "prof_cpu_ms" in x]),
            "wall_ms": _stats([x["prof_wall_ms"] for x in m2v_act if "prof_wall_ms" in x]),
        } if any("prof_qwait_ms" in x for x in m2v_act) else None,
        "xray_totals": xray_totals or None,
    }

    gpu_summary = {
        "windows_total": len(gpu_all),
        "windows_active": len(gpu_act),
        "gpu_work_us": _stats([x["gpu_work_us"] for x in gpu_act]),
        "cb_per_sub": _stats([x["cb_per_sub"] for x in gpu_act]),
        "flush_kb": _stats([x["flush_kb"] for x in gpu_act]),
        "flush_us": _stats([x["flush_us"] for x in gpu_act]),
        "flush_breakdown_kb": {
            "surf": _stats([x["flush_surf_kb"] for x in gpu_act if "flush_surf_kb" in x]),
            "cli_s": _stats([x["flush_cli_s_kb"] for x in gpu_act if "flush_cli_s_kb" in x]),
            "cli_l": _stats([x["flush_cli_l_kb"] for x in gpu_act if "flush_cli_l_kb" in x]),
            "other": _stats([x["flush_other_kb"] for x in gpu_act if "flush_other_kb" in x]),
        } if any("flush_surf_kb" in x for x in gpu_act) else None,
        "gov_windows": gov_all,
    }

    thermal_summary = {
        "temp_c": _stats(thermal_temps),
        "sensors_read": f"{thermal_sensors_last[0]}/{thermal_sensors_last[1]}" if thermal_sensors_last else None,
        "max_throttle": f"{thermal_max_step}/{thermal_max_of}" if thermal_max_of else "0/0",
    }

    touch_summary = {
        "windows": len(touch_all),
        "last": touch_all[-1] if touch_all else None,
        "spi_max_us": max((x["spi_us"] for x in touch_all if x["spi_us"] is not None), default=None),
        "moves_slow_total": sum(x["moves_slow"] for x in touch_all),
        "moves_total": sum(x["moves_total"] for x in touch_all),
    }

    # Check golden invariants from FPSDIAG.md
    invariants_ok = (
        guards["panic"] == 0
        and guards["gpu_hang"] == 0
        and guards["smmu_fault"] == 0
        and guards["wcomp"] == 0
        and guards["spare_miss_4m"] == 0
        and guards["crc_bad"] == 0
        and guards["fb_underruns"] == 0
    )

    return {
        "invariants_ok": invariants_ok,
        "guards": guards,
        "layer1_fb": fb_summary,
        "layer2_frame_timing": ft_summary,
        "layer3_m2v": m2v_summary,
        "layer4_turnip": turnip_last,
        "layer5_gpu": gpu_summary,
        "layer5_thermal": thermal_summary,
        "layer6_touch": touch_summary,
    }


def _fmt_stat(s: dict[str, float] | None, unit: str = "") -> str:
    if not s:
        return "n/a"
    return f"avg={s['avg']}{unit} med={s['med']}{unit} [{s['min']}..{s['max']}] (n={s['n']})"


def print_report(rep: dict[str, Any], path: str) -> None:
    print(f"=== FPSDIAG 6-Layer Report: {path} ===")
    g = rep["guards"]
    status = "PASS" if rep["invariants_ok"] else "FAIL"
    print(
        f"[GUARDS: {status}] panic={g['panic']} gpu_hang={g['gpu_hang']} smmu_fault={g['smmu_fault']} "
        f"wcomp={g['wcomp']} spare_miss={g['spare_miss_4m']} crc_bad={g['crc_bad']} "
        f"underruns={g['fb_underruns']} over_before={g['over_before']} gpu_zone={g['gpu_zone']}"
    )

    l1 = rep["layer1_fb"]
    print(f"\n[Layer 1: MiniIOMobileFramebuffer] active={l1['windows_active']}/{l1['windows_total']}")
    print(f"  FPS      : {_fmt_stat(l1['fps'], ' fps')}")
    print(f"  FB drv   : {_fmt_stat(l1['drv_us'], ' us')} | direct={l1['direct_ratio_pct']}% dsids_max={l1['dsids_max']}")
    print(f"  waitGPU  : {_fmt_stat(l1['wait_gpu_us'], ' us')} | late_swaps={_fmt_stat(l1['late_pct'], '%')}")
    print(f"  pacing   : <10ms {_fmt_stat(l1['pct_u10'], '%')} | p95 {_fmt_stat(l1['p95_ms'], ' ms')} | longest={l1['longest_ms_max']}ms ge35={l1['ge35_total']}")

    l2 = rep["layer2_frame_timing"]
    print(f"\n[Layer 2: backboardd frame_timing] active={l2['windows_active']}/{l2['windows_total']}")
    print(f"  FPS(per) : {_fmt_stat(l2['fps'], ' fps')} | tot={_fmt_stat(l2['tot_us'], ' us')}")
    print(f"  enc/fin  : enc={_fmt_stat(l2['enc_us'], ' us')} (max={l2['max_enc_us']}us) | fin={_fmt_stat(l2['fin_us'], ' us')} (max={l2['max_fin_us']}us)")

    l3 = rep["layer3_m2v"]
    print(f"\n[Layer 3: metal2vulkan timing/xray/prof] active={l3['windows_active']}/{l3['windows_total']}")
    print(f"  enc_run  : {_fmt_stat(l3['enc_run_ms'], ' ms')} | us/draw={_fmt_stat(l3['us_per_draw'], ' us')}")
    print(f"  sub/wait : sub={_fmt_stat(l3['sub_avg_us'], ' us')} | drain={_fmt_stat(l3['drain_us'], ' us')} | wsched={_fmt_stat(l3['wsched_us'], ' us')} | wcomp={l3['wcomp_total']}")
    if l3["phase_prof"]:
        pp = l3["phase_prof"]
        print(f"  phase    : qwait={_fmt_stat(pp['qwait_ms'], ' ms')} | cpu={_fmt_stat(pp['cpu_ms'], ' ms')} | wall={_fmt_stat(pp['wall_ms'], ' ms')}")
    if l3["xray_totals"]:
        print(f"  xray     : {l3['xray_totals']}")

    l4 = rep["layer4_turnip"]
    print("\n[Layer 4: Mesa Turnip rp_mode]")
    if l4:
        print(
            f"  total={l4['total']} gmem={l4['gmem']}({l4['gmem_pct']}%) ld={l4['ld']}(d1={l4['ld_d1']},d3={l4['ld_d3']}) "
            f"sysmem_auto={l4['sysmem_auto']} sysmem_fb={l4['sysmem_fb']} ubwc={l4['ubwc_yes']}/{l4['ubwc_no']}/lin={l4['ubwc_lin']} "
            f"ib_m={l4['ib_merged']}/{l4['ib_in']}({l4['ib_merge_pct']}%)"
        )
    else:
        print("  n/a")

    l5g = rep["layer5_gpu"]
    l5t = rep["layer5_thermal"]
    print(f"\n[Layer 5: HakiosGPU / adreno:gov / thermal] active={l5g['windows_active']}/{l5g['windows_total']}")
    print(f"  GPU work : {_fmt_stat(l5g['gpu_work_us'], ' us')} | CB/sub={_fmt_stat(l5g['cb_per_sub'])}")
    print(f"  flush    : {_fmt_stat(l5g['flush_kb'], ' KB')} in {_fmt_stat(l5g['flush_us'], ' us')}")
    if l5g["flush_breakdown_kb"]:
        fbk = l5g["flush_breakdown_kb"]
        print(
            f"  flush KB : surf={fbk['surf']['avg'] if fbk['surf'] else 0} "
            f"cS={fbk['cli_s']['avg'] if fbk['cli_s'] else 0} "
            f"cL={fbk['cli_l']['avg'] if fbk['cli_l'] else 0} "
            f"o={fbk['other']['avg'] if fbk['other'] else 0}"
        )
    if l5g["gov_windows"]:
        print(f"  gov      : {len(l5g['gov_windows'])} windows, last={l5g['gov_windows'][-1]}")
    print(f"  thermal  : {_fmt_stat(l5t['temp_c'], ' C')} | sensors={l5t['sensors_read']} | max_throttle={l5t['max_throttle']}")

    l6 = rep["layer6_touch"]
    print(f"\n[Layer 6: onyx-touch] windows={l6['windows']}")
    if l6["last"]:
        pct = round(100.0 * l6["moves_slow_total"] / l6["moves_total"], 2) if l6["moves_total"] else 0.0
        print(
            f"  last={l6['last']['reads']}/{l6['last']['polls']} pts={l6['last']['pts']} "
            f"crc_bad={l6['last']['crc_bad']} hdr_bad={l6['last']['hdr_bad']} "
            f"spi_max={l6['spi_max_us']}us moves>13ms={l6['moves_slow_total']}/{l6['moves_total']} ({pct}%)"
        )
    else:
        print("  n/a")


def main() -> int:
    ap = argparse.ArgumentParser(description="Analyze 6-layer FPS diagnostics from an Onyx Darwin 27.2 session log.")
    ap.add_argument("log", help="Path to session log file")
    ap.add_argument("--json", action="store_true", help="Emit JSON output")
    ap.add_argument("--min-frames", type=int, default=100, help="Min frames per 5s window to count as active")
    args = ap.parse_args()

    p = Path(args.log)
    lines = p.read_text(encoding="utf-8", errors="replace").splitlines()
    rep = parse_fpsdiag_log(lines, min_active_frames=args.min_frames)
    if args.json:
        print(json.dumps(rep, indent=2))
    else:
        print_report(rep, str(p))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
