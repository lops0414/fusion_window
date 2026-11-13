import pathlib
p=pathlib.Path("AGENTS.md"); t=p.read_text(encoding="utf-8").replace("\r\n","\n")
# compact R29
i=t.find("## R29 —"); j=t.find("## R30 —")
r29="""## R29 — 终极验收：`ui_regedit` 1:1 对标 regedit + 真实注册表

- 必须 Win32 Registry API（`RegOpenKeyEx/RegEnumKeyEx/RegEnumValue/RegQueryValueEx/RegSetValueEx/...`），
  支持 64/32 视图；**禁止 mock/JSON 快照**；大键 R21 虚拟化 + 游标增量枚举。
- 功能对拍：五根键懒加载、三列（名称/类型/数据）与格式化（DWORD/QWORD/BINARY/EXPAND_SZ/MULTI_SZ/NONE）、
  地址栏、新建项/值、F2 改名、Delete（子项确认）、双击编辑、F5 保留选中、Ctrl+F/F3、收藏夹、
  `.reg` 导入导出（UTF-16LE roundtrip）、只读模式、状态栏、多选删除。
- UI 全部用本项目控件：R21/R24/R25/R22/R19/R23/R16；行高 28、列宽可拖。
- 安全：默认只读；写入需显式开关（红色）；写前导出 `%TEMP%\\fusion_regedit_backup_<ts>.reg`；
  HKLM 二次确认；测试写只允许 `HKCU\\Software\\FusionWindow\\Regedit\\Sandbox`；asInvoker 不提权。
- 验收：与 `reg.exe query /s` 0 差异（给 N/M）；`HKLM\\SOFTWARE\\Classes` 万级展开 `p50≤17.5/p99≤20/over=0`；
  沙箱闭环落盘、导入导出 roundtrip、只读写入不崩、关窗 <2s、双配置 exit=0；
  `regedit_parity.txt` + 截图 + 10s 录屏。细节见 `docs/REGEDIT_ACCEPTANCE.md`。

"""
t=t[:i]+r29+t[j:]
# add ban to R4
old="""- **禁止“后台只发布原子值、帧首再改 TextBlock”**：后台线程必须**直接写控件属性**（`TextBlock.text` 等），"""
new="""- **禁止应用/示例直接调用 `fusion::platform::UiWindowLoop::Instance().RequestRedraw()`**：
  属性写入、`animate/transition`、结构变更等路径必须由框架自己请求帧；只有 platform/App 内部允许直接调用。
- **禁止“后台只发布原子值、帧首再改 TextBlock”**：后台线程必须**直接写控件属性**（`TextBlock.text` 等），"""
assert t.count(old)==1
t=t.replace(old,new)
p.write_text(t,encoding="utf-8",newline="\n"); print("bytes=",p.stat().st_size)
