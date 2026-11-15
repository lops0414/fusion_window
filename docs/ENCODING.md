# 编码规范与乱码修复（ENCODING）

## 0. 规则

- 仓库内所有源码/文档/脚本统一 **UTF-8 无 BOM**；行尾保持原样（LF/CRLF 不因修乱码而改）。
- 禁止中文乱码；提交前必须跑：

  ```powershell
  python tools/check_encoding.py
  # 期望：files with mojibake: 0
  ```

- `tools/check_encoding.py` 扫描 `include/ src/ tests/ examples/ tools/ deps/ docs/` 与根目录
  `AGENTS.md`、`CMakeLists.txt`；命中任一即退出码 1。

## 1. 乱码是怎么来的

典型是 **UTF-8 文本被按 cp936/GBK 解码，又把结果存成 UTF-8**：

1. 原文件是 UTF-8：`窗` = `E7 AA 97`；
2. 某工具把它当 GBK 解码：`E7 AA` 可能凑成一个 GBK 字，`97` 落单；
3. 落单字节被替换成 `?`，结果再存成 UTF-8。

于是看到 `U+7ED0 U+6940 U+5F5B` 这类"二次乱码"，且句子末尾常多一个 `?`（丢了一个 UTF-8 续字节）。
`deps/utils/console.hpp` 曾是 **UTF-16LE + BOM**，属于另一类，已统一转 UTF-8 无 BOM。

## 2. 修复方法：逐行 GBK/GB18030 回滚

**只对命中行**做，整文件全局回滚会把正常中文也搅坏：

```python
fixed = line.encode('gb18030').decode('utf-8', errors='replace')
```

- 优先 `gb18030`（覆盖 cp936 的 PUA / `€` 等字符）；纯经典乱码用 `gbk` 也可。
- 回滚后必须重新校验：不含嫌疑字、不含 U+FFFD、能正常解码。
- 丢字节处会出现 U+FFFD 或 `?`：按上下文补回。优先用**干净中文语料**的 bigram
  选候选字（例如 `窗` + `口`、`模` + `型`、`）` + `。`），再人工复核语义。
- 不允许用"删掉中文注释"来消灭乱码。

## 3. 不可逆 `?` 的处理原则

- `?` 紧跟汉字（或 U+FFFD）且该行还有其它乱码迹象 → 视为丢字节，按上下文补写。
- 代码/符号里的 `?` 不是丢字节：三目 `a ? b : c`、链接符号 `` `?__tlregdtor@@YAHXZ` ``、
  字符串 `"?"` 等一律保持原样。
- 中文正文里确有疑问语气时用**全角 `？`**，避免与丢字节 `?` 混淆。
- 本次全仓修复后，`?` 紧邻汉字的命中为 0；剩余 25 处 `?` 均为代码/符号（已逐条核对）。

## 4. 检查工具

```powershell
python tools/check_encoding.py          # 只看前 25 个文件
python tools/check_encoding.py --all    # 全部
```

输出三列：`suspect`（嫌疑乱码字）、`lost-bytes`（`?` 紧跟汉字）、`not-utf8`（非 UTF-8 / BOM）。
`SUSPECT` 集合用 `\uXXXX` 转义写在脚本里，避免检查脚本自身被误判。

## 5. 验收口径

- `python tools/check_encoding.py` → `files with mojibake: 0`，exit 0；
- Release/Debug 构建 0 error，39 exe；
- gallery / animation / scrollbar / hello 回归 exit 0；
- 规则见 `AGENTS.md` R54；历史病例归档在 `docs/RULES_ARCHIVE.md`。
