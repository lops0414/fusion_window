# 弹层阴影实现（R47）

## 结论
- 首选 D2D `CLSID_D2D1Shadow`：blurRadius=12、offsetY=4、spread=0、alpha 0.12(light)/0.20(dark)。
- 本机实测：`CreateEffect(CLSID_D2D1Shadow)` 成功，但**输出为空**（同链路 GaussianBlur 正常）。
  已采用的等价实现：**高斯数学**，σ = blurRadius/2 = 6，offsetY=4，margin=16，alpha 同上，
  预乘黑位图缓存后 `DrawBitmap`。

## 采样（light，距边 2/6/12 DIP）
- top 5/1/0，bottom 19/11/4，left 11/5/0，right 11/5/1 → 单调、相邻差 ≤8、左右差 ≤1、底部>顶部。

## TODO
- 有空再查 D2D1Shadow 空输出的原因（驱动/D2D 版本/效果链）；若修复则切回 D2D1Shadow 并保留同一组采样。

## 统一（2026-11-12 追加）
- 唯一弹层表面入口：`detail::DrawPopupSurface`（内部调用本文件的阴影参数）。Select/Combobox 已是该路径。
- Popover / DropdownMenu / ContextMenu / Command / Tooltip / DatePicker / ColorPicker 必须改用同一入口，
  禁止各自再画多层实心/粗描边冒充阴影。
- 层级：弹层同属 Popup lane，按**打开序号**置顶（后开的在最上）；主题菜单与页面弹层不得互相压错。

## Select ⇄ Popover 一致性 + Popover 高度（2026-11-12 追加）
- 表面参数（tokens.popover / 1px tokens.border / 圆角 8 / R47 阴影 margin16 offsetY4 alpha .12|.20）
  两边已逐像素一致：`artifacts/selftest/popup_surface_parity.txt`
  `select_vs_popover_maxDelta=0`（light/dark 各一次，2/6/12DIP × 四边 × RGB）。
- "Popover 阴影更重/更硬"的根因不是阴影参数，而是 **Popover 面板高度写死**（`16*2 + 24 + 8 + 20 = 84DIP`），
  正文第二行被裁在面板底边上：裁断的字形紧贴 1px border，视觉上把底边读成"硬边重阴影"；
  同时小面板（280DIP 宽）上同样的 16DIP 阴影带相对占比更大。
- 修法：Popover 高度 = `2×padding + 实测标题高 + 6 + 实测正文高`（DWrite `IDWriteTextLayout` 实测，
  失败才退化为按字宽估算），`ContentLayout` 与绘制共用同一组矩形；正文最后一行
  `bottom ≤ panel.bottom − padding`（`popoverContentClipped=0`）。
