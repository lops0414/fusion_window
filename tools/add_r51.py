import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
r51 = """
## R51 — System 标题栏三键的悬停过渡必须由 DWM 完整播完（禁止中途停滞）

- **事故**：录屏逐帧（30fps）测得关闭键 hover 淡入在约 60% 处**停住 ~300ms**，随后跳到终值；从非客户区进入客户区时同样卡住。
- **根因类别**：应用拦截/吞掉了 NC 鼠标消息（`WM_NCMOUSEMOVE`/`WM_NCMOUSELEAVE`），或覆盖了 NC 区域重绘，DWM 的过渡动画失去驱动。
- **要求**：
  1. `WindowFrame::System` 下，三键区域的 NC 鼠标消息必须**原样转发 `DefWindowProc`**（含 `WM_NCMOUSELEAVE`），
     应用不得 `return 0` 吞掉、不得 `SetCapture`、不得用自绘覆盖三键像素；
  2. 指针从 NC 三键进入客户区时，必须让 DWM 收到离开事件并把淡出播完，不得停在中值；
  3. 过渡必须**单调**（淡入只增、淡出只减），相邻帧差有界，禁止 >100ms 的平台（stall）；
  4. 应用自己的 band hover 动画与 DWM 三键动画互不覆盖：三键像素只由 DWM 画。
- **验收（逐帧，不许只看一眼）**：录屏 30fps → 逐帧取关闭键区域 RGB：
  `fadeIn` 序列单调、`fadeOut` 序列单调、`maxPlateauMs ≤ 100`、终值误差 ≤2/255；
  记录 `artifacts/selftest/caption_fade_frames.txt`：
  `caption_fade fps=30 frames=.. monotonicIn=1 monotonicOut=1 maxPlateauMs=.. endDelta=.. pass=1`
  + 中间帧拼图（`artifacts/record/sheet_*.png`）。
"""
if "## R51 —" not in t:
    t = t.rstrip("\n") + "\n" + r51
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
