import pathlib
for n in ("primitives","overlay","input"):
    p=pathlib.Path(f"src/{n}_test.cpp")
    p.write_text('#include <windows.h>\n\n// 占位：由 '+n+' track 实现真实窗口与 --auto 断言（R37/R44）。\nint main() {\n\treturn 0;\n}\n',encoding="utf-8",newline="\n")
print("stubs fixed")
