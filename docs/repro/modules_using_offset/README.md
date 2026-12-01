# 最小复现：模块化 TU 下 `using` 引入间接基类数据成员的地址错位

报告正文见 [`../../BUG_MODULES_USING_OFFSET.md`](../../BUG_MODULES_USING_OFFSET.md)。

## 怎么跑

```powershell
call "D:\Apps\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"
cd docs\repro\modules_using_offset
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1
```

## 预期输出

模块版（错误）：

```
=== MODULE ===
sizeof(B)=32 sizeof(WF)=16
b=... b wf=...+8 bw=...+8 wfw=...+16 deltaB=8 deltaWF=8
after: viaUsing=240 viaBase=0          <- 写入落到 WF 的 vtable 槽位，真成员仍是 0
```

非模块对照（正确）：

```
=== CONTROL (no modules) ===
b=... wf=...+8 bw=...+16 wfw=...+16 deltaB=16 deltaWF=8
after: viaUsing=240 viaBase=240        <- 两边一致
```

`deltaB`（经派生类名取址）在模块版里少了 8 字节 = `WF` 子对象相对 `B` 的偏移；
`deltaWF`（经基类引用取址）两边都正确。

## 文件

| 文件 | 作用 |
|---|---|
| `m.cppm` | 模块接口：`B : FacadeRoot, Comp(→WF→DragTarget), Opt, Slots, Events`，`using WF::widthValue;` |
| `main.cpp` | 消费者：成员指针类型断言（编译期通过）+ 地址/写入对照 |
| `control_no_module.cpp` | 同一份结构，单 TU 无模块，作为对照 |
