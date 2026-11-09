p = r'D:\contribute\fusion_window\docs\HIT_TEST_QUADTREE.md'
t = open(p, 'r', encoding='utf-8').read().replace('\r\n', '\n')
anchor = '- **K 个 arena**（K=4），`freeArenas(K)` 计数信号量保护归属'
note = '''> **实现约束（用户拍板）**：不要自研 arena/内存池，统一用 **`std::pmr`**：
> 每个快照槽 = 一个 `std::pmr::monotonic_buffer_resource`（绑定固定大小缓冲，耗尽即失败，不向系统无限要内存），
> 节点/条目容器用 `std::pmr::vector` / `std::pmr::unordered_map` 并传入该 resource；
> compaction = `resource->release()` 后重建；K 个 resource 由 `freeArenas(K)` 管归属。
> 下文出现的 "arena" 一律指 **pmr resource**，不是自研分配器。

'''
assert t.count(anchor) == 1
t = t.replace(anchor, note + anchor)
open(p, 'w', encoding='utf-8', newline='\n').write(t)
print('pmr note inserted')