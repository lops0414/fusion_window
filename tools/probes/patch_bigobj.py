p = r'D:\contribute\fusion_window\CMakeLists.txt'
raw = open(p, 'rb').read()
txt = raw.decode('utf-8-sig').replace('\r\n', '\n')
old = 'target_link_libraries(ui_gallery PRIVATE fusion_ui)\n'
new = ('target_link_libraries(ui_gallery PRIVATE fusion_ui)\n'
       '# gallery/catalog.hpp 把 17 页的控件工厂都放进 gallery.cpp 这一个 TU，\n'
       '# Debug 下每个控件的 COMDAT 节叠加会超过对象文件格式上限（C1128），\n'
       '# 只对 ui_gallery 放开 /bigobj（Release 也一致，避免两配置行为分叉）。\n'
       'target_compile_options(ui_gallery PRIVATE "/bigobj")\n')
assert txt.count(old) == 1, txt.count(old)
txt = txt.replace(old, new)
open(p, 'wb').write(b'\xef\xbb\xbf' + txt.replace('\n', '\r\n').encode('utf-8'))
print('PATCHED CMakeLists.txt')