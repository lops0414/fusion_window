import pathlib
p = pathlib.Path("AGENTS.md")
t = p.read_text(encoding="utf-8").replace("\r\n", "\n")
r54 = """
## R54 — `include/ui` 目录必须分类收口，禁止裸文件

- **顶层只允许目录**：`api/ core/ components/ detail/ gfx/ theme/`；`include/ui/*.hpp` 一个都不许有。
  新增顶层目录必须先在 `docs/UI_TREE.md` 登记职责，否则视为违规。
- **`components/` 根下只允许子目录**：`primitives/ inputs/ overlays/ data/ text/`（可按需增加子目录，
  但组件文件一律进子目录）；`primitives` 放基础件、`inputs` 放输入类、`overlays` 放弹层/菜单、
  `data` 放列表/表格/树/滚动/分栏等数据展示、`text` 放纯文本展示。
- **一个概念一个文件**：同义重复（如 `combo_box.hpp` vs `combobox.hpp`）必须合并成一个并改所有引用；
  禁止两份同名类/复制变体。
- **include 规范**：`#include "ui/<dir>/<file>.hpp"`；禁止旧路径（`ui/app.hpp` 等）、禁止 `../` 跨目录相对包含；
  `detail/` 只允许被 `ui/` 内部包含。
- **新增文件流程**：先归目录 → 在 `docs/UI_TREE.md` 写归属 → 再提交；没归属目录的源文件一律退回。
- 验收 `ui_tree.txt`：`topLevelFiles=0 componentRootFiles=0 moved=N dupRemoved=.. build=1 regress=1 pass=1`
  + `docs/UI_TREE.md` 与 `git ls-files include/ui` 一致 + Release/Debug 全量构建绿
  + `demo_regress`/`ui_gallery --auto` 回归 + 各 demo 能启动。
"""
if "## R54 —" not in t:
    t = t.rstrip("\n") + "\n" + r54
p.write_text(t, encoding="utf-8", newline="\n")
print("bytes =", p.stat().st_size)
