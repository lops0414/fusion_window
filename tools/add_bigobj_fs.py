p = r'D:\contribute\fusion_window\CMakeLists.txt'
t = open(p, encoding='utf-8').read().replace('\r\n', '\n')
if '/bigobj>' in t and '/FS>' in t:
    print('already patched')
else:
    old = '    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/MP${FUSION_LOGICAL_CORES}>")'
    assert t.count(old) == 1, t.count(old)
    new = ('    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/MP${FUSION_LOGICAL_CORES}>")\n'
           '    # header-heavy 模板展开会超对象节数上限（C1128）→ /bigobj；\n'
           '    # /MP 并行写 PDB 会撞 C1041 → /FS 强制串行写 PDB。\n'
           '    add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/bigobj>" "$<$<COMPILE_LANGUAGE:CXX>:/FS>")')
    t = t.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='\n').write(t)
    print('patched')