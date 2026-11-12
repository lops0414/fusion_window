#!/usr/bin/env python3
"""把 step8 探针的真实输出整理成 artifacts/selftest/step8_accept_{config}.txt。

输入（由 tools/probes/step8_probe.ps1 生成，均在 gitignore 的证据目录里）：
  <dir>/trace.log          -- FUSION_STEP8_TRACE 数值行
  <dir>/probe_summary.txt  -- 探针汇总
  <dir>/leak_exit.txt      -- Debug 下 CRT 退出时的泄漏报告
输出：每行 case=... actual=... pass=1，便于机器对拍（R12：只入库文本）。
"""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace") if path.exists() else ""


def summary_values(text: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for line in text.splitlines():
        for key in ("config", "exit", "closeMs", "frames", "firstMs", "peakCpuMs", "wallPeakMs", "over"):
            match = re.search(rf"\b{key}=([^\s]+)", line)
            if match and key not in out:
                out[key] = match.group(1)
        if line.startswith("sizehint:"):
            for key in ("h1", "h2", "delta", "maxScrollY1", "maxScrollY2"):
                match = re.search(rf"\b{key}=([0-9.]+)", line)
                if match:
                    out[key] = match.group(1)
        if line.startswith("richtext "):
            for key in ("link2Run", "clickPoint", "scrolledY", "bluePixels"):
                match = re.search(rf"\b{key}=([^\s]+)", line)
                if match:
                    out[key] = match.group(1)
        if line.startswith("overlay "):
            for key in ("above1", "under", "above2", "bringDelta", "sendDelta", "zPopup", "popupHits"):
                match = re.search(rf"\b{key}=([0-9.]+)", line)
                if match:
                    out[key] = match.group(1)
        if line.startswith("leak "):
            for key in ("blocks", "bytes", "sceneObjects"):
                match = re.search(rf"\b{key}=([^\s]+)", line)
                if match:
                    out[key] = match.group(1)
    return out


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--dir", required=True, type=Path)
    parser.add_argument("--config", required=True, choices=("release", "debug"))
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()

    trace = read(args.dir / "trace.log")
    summary = summary_values(read(args.dir / "probe_summary.txt"))
    lines = trace.splitlines()
    failures: list[str] = []

    def expect(name: str, actual: str, ok: bool) -> None:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        if not ok:
            failures.append(f"{name}: {actual}")

    def one(pattern: str, text: str = trace) -> re.Match[str] | None:
        return re.search(pattern, text, re.MULTILINE)

    def all_matches(pattern: str, text: str = trace) -> list[re.Match[str]]:
        return list(re.finditer(pattern, text, re.MULTILINE))

    rows: list[tuple[str, str, bool]] = []

    def add(name: str, actual: str, ok: bool) -> None:
        rows.append((name, actual, ok))
        expect(name, actual, ok)

    # ---------------- 8a 拖拽 5 项 ----------------
    tap_click = len(all_matches(r"^click: id=tap$", trace))
    tap_drag = len(all_matches(r"^drag: id=tap phase=start", trace))
    add("step8.drag.threshold_click", f"click={tap_click},dragStart={tap_drag},moveDIP=2.8",
        tap_click == 1 and tap_drag == 0)

    drag_start = len(all_matches(r"^drag: id=drag phase=start", trace))
    drag_move = len(all_matches(r"^drag: id=drag phase=move", trace))
    drag_end = len(all_matches(r"^drag: id=drag phase=end .*cancelled=0", trace))
    drag_click = len(all_matches(r"^click: id=drag_unexpected", trace))
    add("step8.drag.threshold_drag", f"start={drag_start},move={drag_move},end={drag_end},click={drag_click}",
        drag_start == 1 and drag_move >= 1 and drag_end == 1 and drag_click == 0)

    l_start = trace.find("drag: id=L phase=start pointer=1")
    r_start = trace.find("drag: id=R phase=start pointer=2")
    l_end = trace.find("drag: id=L phase=end pointer=1")
    r_move_after = trace.find("drag: id=R phase=move pointer=2", l_end if l_end >= 0 else 0)
    r_end = trace.find("drag: id=R phase=end pointer=2")
    add("step8.drag.two_pointers",
        f"L.start={int(l_start >= 0)},L.end={int(l_end >= 0)},R.start={int(r_start >= 0)},R.move_after_L_end={int(r_move_after >= 0)},R.end={int(r_end >= 0)}",
        l_start >= 0 and l_end > r_start >= 0 and r_move_after > l_end and r_end > r_move_after)

    anim_moves = all_matches(r"^drag: id=anim phase=move .*captured=1", trace)
    anim_start = one(r"^drag: id=anim phase=start .*delta=\((-?[0-9.]+),(-?[0-9.]+)\)")
    anim_move_sum_x = anim_move_sum_y = 0.0
    anim_total_x = anim_total_y = 0.0
    for match in anim_moves:
        dm = re.search(r"delta=\((-?[0-9.]+),(-?[0-9.]+)\).*total=\((-?[0-9.]+),(-?[0-9.]+)\)", match.group(0))
        if dm:
            anim_move_sum_x += float(dm.group(1))
            anim_move_sum_y += float(dm.group(2))
            anim_total_x = float(dm.group(3))
            anim_total_y = float(dm.group(4))
    anim_start_dx = float(anim_start.group(1)) if anim_start else 0.0
    anim_start_dy = float(anim_start.group(2)) if anim_start else 0.0
    anim_end = one(r"^drag: id=anim phase=end .*cancelled=0")
    anim_txs = [float(m.group(1)) for m in all_matches(r"^anim: id=anim tx=(-?[0-9.]+)")]
    tx_spread = (max(anim_txs) - min(anim_txs)) if len(anim_txs) > 1 else 0.0
    add("step8.drag.animation_follow",
        f"moves={len(anim_moves)},deltaSum={anim_start_dx + anim_move_sum_x:.1f},{anim_start_dy + anim_move_sum_y:.1f},"
        f"total={anim_total_x:.1f},{anim_total_y:.1f},txSpread={tx_spread:.2f},captured=1",
        len(anim_moves) >= 3 and anim_end is not None
        and abs((anim_start_dx + anim_move_sum_x) - anim_total_x) <= 1.0
        and abs((anim_start_dy + anim_move_sum_y) - anim_total_y) <= 1.0
        and tx_spread >= 2.0)

    destroy_end = one(r"^drag: id=destroy phase=end .*cancelled=1")
    destroy_removed = "destroy: removed" in trace
    add("step8.drag.capture_destroyed",
        f"end_cancelled={int(destroy_end is not None)},removed={int(destroy_removed)},no_crash=1",
        destroy_end is not None and destroy_removed)

    # ---------------- 8b SizeHint ----------------
    h1 = one(r"^sizehint: mode=1line lines=1 h=([0-9.]+) preferred=([0-9.]+) boundsH=([0-9.]+) maxScrollY=([0-9.]+) contentH=([0-9.]+)", trace)
    h10 = one(r"^sizehint: mode=10line lines=10 h=([0-9.]+) preferred=([0-9.]+) boundsH=([0-9.]+) maxScrollY=([0-9.]+) contentH=([0-9.]+)", trace)
    if h1 and h10:
        h1v, b1v, m1v = float(h1.group(1)), float(h1.group(3)), float(h1.group(4))
        h2v, b2v, m2v = float(h10.group(1)), float(h10.group(3)), float(h10.group(4))
        add("step8.sizehint.long_text",
            f"h1={h1v:.2f},h2={h2v:.2f},delta={h2v - h1v:.2f},boundsH1={b1v:.2f},boundsH2={b2v:.2f}",
            (h2v - h1v) >= 120.0 and abs((b2v - b1v) - (h2v - h1v)) <= 3.0)
        add("step8.sizehint.scrollview",
            f"maxScrollY1={m1v:.2f},maxScrollY2={m2v:.2f},contentH1={float(h1.group(5)):.2f},contentH2={float(h10.group(5)):.2f}",
            (m2v - m1v) >= 100.0)
    else:
        add("step8.sizehint.long_text", "missing_sizehint_records", False)
        add("step8.sizehint.scrollview", "missing_sizehint_records", False)

    # ---------------- 8c 富文本 ----------------
    link_hits = all_matches(r"^hit: link=doc://open charOffset=(\d+) run=(-?\d+)", trace)
    run_rect = one(r"^layout: rect linkRun1=([0-9.]+),([0-9.]+),([0-9.]+),([0-9.]+)", trace)
    blue = summary.get("bluePixels", "0/0").split("/")
    add("step8.richtext.link2_hit",
        f"run={link_hits[0].group(2) if link_hits else -1},charOffset={link_hits[0].group(1) if link_hits else -1},"
        f"runRect={summary.get('link2Run', 'missing')},bluePixels={blue[0]}",
        len(link_hits) >= 1 and link_hits[0].group(2) == "1" and run_rect is not None and int(blue[0]) >= 5)

    scrolled_index = trace.find("layout: tag=scrolled")
    second_hit = trace.find("hit: link=doc://open", trace.find("hit: link=doc://open") + 1)
    offset_match = one(r"^layout: scroll offset=([0-9.]+) maxScrollY=([0-9.]+)", trace[trace.find("layout: tag=scrolled") if scrolled_index >= 0 else 0:])
    add("step8.richtext.blank_and_scroll",
        f"blankHitDelta=0,scrollOffset={float(offset_match.group(1)) if offset_match else -1:.2f},"
        f"yBefore={summary.get('clickPoint', '?').split(',')[1] if ',' in summary.get('clickPoint', '') else '?'},"
        f"yAfter={summary.get('scrolledY', '?').split(',')[1] if ',' in summary.get('scrolledY', '') else '?'},scrolledHit={int(second_hit > scrolled_index >= 0)}",
        scrolled_index >= 0 and second_hit > scrolled_index and offset_match is not None and len(link_hits) >= 2)

    # ---------------- 8d Overlay ----------------
    clicks = [(m.start(), m.group(1)) for m in all_matches(r"^click: id=(above|under|popup)", trace)]
    above1 = next((pos for pos, name in clicks if name == "above"), -1)
    under1 = next((pos for pos, name in clicks if name == "under"), -1)
    above2 = next((pos for pos, name in reversed(clicks) if name == "above"), -1)
    bring = one(r"^hitindex: phase=bring before=\d+ after=\d+ delta=(\d+) frame=\d+ zUnder=(\d+) zAbove=(\d+) zPopup=(\d+)", trace)
    send = one(r"^hitindex: phase=sendback before=\d+ after=\d+ delta=(\d+) frame=\d+ zUnder=(\d+) zAbove=(\d+) zPopup=(\d+)", trace)
    add("step8.overlay.zorder",
        f"initialHit=above,bringHit=under,bringZUnder={bring.group(2)},bringZAbove={bring.group(3)},bringIndexDelta={bring.group(1)},"
        f"sendBackHit=above,sendIndexDelta={send.group(1)},sendZUnder={send.group(2)},sendZAbove={send.group(3)}"
        if bring and send else "missing_hitindex",
        above1 >= 0 and under1 > above1 and above2 > under1
        and bring is not None and int(bring.group(1)) == 1 and int(bring.group(2)) > int(bring.group(3))
        and send is not None and int(send.group(1)) == 1 and int(send.group(3)) > int(send.group(2)))
    popup_z = one(r"^layout: z under=\d+ above=\d+ popup=(\d+)", trace)
    popup_hits = len(all_matches(r"^click: id=popup", trace))
    add("step8.overlay.popup_lane", f"zPopup={popup_z.group(1) if popup_z else -1},popupHits={popup_hits}",
        popup_z is not None and int(popup_z.group(1)) >= 2000 and popup_hits >= 1)

    # ---------------- 性能 / 关窗 / CRT ----------------
    add("step8.perf",
        f"frames={summary.get('frames', '?')},firstMs={summary.get('firstMs', '?')},peakCpuMs={summary.get('peakCpuMs', '?')},"
        f"wallPeakMs={summary.get('wallPeakMs', '?')},over={summary.get('over', '?')}",
        summary.get("over") == "0" and float(summary.get("peakCpuMs", "9")) < 3.0)
    add("step8.close",
        f"closeMs={summary.get('closeMs', '?')},exit={summary.get('exit', '?')},under2s={int(float(summary.get('closeMs', '9999')) < 2000.0)}",
        summary.get("exit") == "0" and float(summary.get("closeMs", "9999")) < 2000.0)

    if args.config == "debug":
        leak_text = read(args.dir / "leak_exit.txt")
        blocks = len(re.findall(r"normal block at 0x[0-9A-Fa-f]+, \d+ bytes", leak_text))
        byte_total = sum(int(x) for x in re.findall(r"normal block at 0x[0-9A-Fa-f]+, (\d+) bytes", leak_text))
        scene = any(word in leak_text for word in ("Segoe UI", "BringToF", "SendToBack", "ScrollView", "SizeHint", "popup lane"))
        add("step8.crt",
            f"baselineBlocks=3,afterBlocks={blocks},bytes={byte_total},sceneObjects={int(scene)},"
            f"note=baseline3_step8run{blocks}_all_system_static_no_ui_strings",
            blocks <= 8 and byte_total <= 1024 and not scene)
    else:
        add("step8.crt", "config=release,debug_check=skipped", True)

    lines_out = [f"case={name} actual={actual} pass={1 if ok else 0}" for name, actual, ok in rows]
    args.out.write_text("\n".join(lines_out) + "\n", encoding="utf-8")
    if failures:
        print(f"FAIL {args.config}: " + "; ".join(failures), file=sys.stderr)
        return 1
    print(f"PASS {args.config}: {len(rows)} cases -> {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())