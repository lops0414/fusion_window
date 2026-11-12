import pathlib
p = pathlib.Path(r'D:\contribute\fusion_window\AGENTS.md')
t = p.read_text(encoding='utf-8').replace('\r\n', '\n')

# R39：实现文件改为 scroll_bar.hpp；scrollbar_unified.hpp 必须消失
t = t.replace(
    "1. **唯一实现**：全库只允许一个 `ui::ScrollBar`（`scrollbar_unified.hpp` 为实现，\n     `scroll_bar.hpp` 只能做转发 include 或删除）；禁止第二份同名类、禁止复制粘贴变体；",
    "1. **唯一实现 + 唯一文件**：全库只允许一个 `ui::ScrollBar`，**只放在 `include/ui/components/scroll_bar.hpp`**；\n     `scrollbar_unified.hpp` 必须删除（内容合并进 `scroll_bar.hpp`），不得保留第二个滚动条头文件；")
t = t.replace("     - 控件文件里不得出现 `DrawRoundedRectangle(...thumb...)`、`SetScrollY` 自算比例、\n     `IDC_SIZEWE` 自建滚动条等；",
              "     - 控件文件里不得出现 `DrawRoundedRectangle(...thumb...)`、`SetScrollY` 自算比例、\n     `IDC_SIZEWE` 自建滚动条等；")
t = t.replace("  只允许出现在 `scrollbar_unified.hpp`/`scroll_bar.hpp`（R39 唯一实现）。",
              "  只允许出现在 `scroll_bar.hpp`（R39/R40 唯一实现）。")
t = t.replace("`scrollbar_unified.hpp`/`scroll_bar.hpp`；`combo_box`、`chip_strip`、`image_frame`",
              "`scroll_bar.hpp`；`combo_box`、`chip_strip`、`image_frame`")
t = t.replace("`scrollbar_single_source impl=scrollbar_unified.hpp gallery=same diff_px=0 classCount=1 pass=1`",
              "`scrollbar_single_source impl=scroll_bar.hpp gallery=same diff_px=0 classCount=1 pass=1`")
t = t.replace("`scrollbar_single_source impl=scrollbar_unified.hpp", "`scrollbar_single_source impl=scroll_bar.hpp")

r40 = """
## R40 — 全库**只有一个滚动条文件：`include/ui/components/scroll_bar.hpp`**

- **要求**：
  1. `ui::ScrollBar` 的实现、`ScrollableContent`、`ReserveExtent()`、淡入淡出、命中、拖动、翻页全部在
     **`include/ui/components/scroll_bar.hpp`** 一个文件里；
  2. **`scrollbar_unified.hpp` 必须删除**（内容合并/改名进 `scroll_bar.hpp`），全仓不得再有该文件名；
     其它任何 `scrollbar*.hpp`/`scroll_bar_*.hpp` 也不允许存在；
  3. 所有控件/gallery/测试只 `#include "ui/components/scroll_bar.hpp"`，禁止 include 其它滚动条头；
  4. 验收：
     a) `git ls-files include/ui/components | grep -i scrollbar` 只能出现 `scroll_bar.hpp`；
     b) `git grep -n "scrollbar_unified"` 返回空；
     c) `git grep -n "class ScrollBar" -- include/ui/components` 只有 1 处；
     d) `git grep -n "scroll_bar.hpp"` 覆盖所有可滚动控件 + gallery + 测试；
     e) `artifacts/selftest/scrollbar_single_file.txt`：
        `scrollbar_single_file file=scroll_bar.hpp others=0 classCount=1 includes=all pass=1`。
- **迁移顺序**：把 `scrollbar_unified.hpp` 内容整体搬进 `scroll_bar.hpp`（保留现有 `ui::ScrollBar` 语义），
  改所有 include，删旧文件，跑 audit + 双配置编译 + gallery 像素对拍（R39）。
"""

if '## R40 —' not in t:
    t = t.rstrip('\n') + '\n' + r40
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('R40 added, bytes =', len(t.encode('utf-8')))