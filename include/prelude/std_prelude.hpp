// 标准库预置（不含 <coroutine>，协程头单独在需要它的模块单元 purview 里包含）。
//
// 为什么单独一支：MSVC 19.52 里 GMF 中的 std::coroutine_traits 在协程模板里查不到（C3774），
// <coroutine> 必须出现在某个模块单元的 purview 里；而它一旦同时出现在两个分区，
// std::coroutine_handle<T> 就会变成两个不同的类型 → 协程句柄跨分区不兼容。
// 所以 <coroutine> 只由 :base 导出一次，:core 通过 import :base 拿到同一份。
#ifndef FUSION_PRELUDE_STD_PRELUDE_HPP
#define FUSION_PRELUDE_STD_PRELUDE_HPP

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <concepts>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <latch>
#include <limits>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <ostream>
#include <random>
#include <ranges>
#include <semaphore>
#include <shared_mutex>
#include <source_location>
#include <span>
#include <sstream>
#include <stop_token>
#include <string>
#include <string_view>
#include <syncstream>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#endif // FUSION_PRELUDE_STD_PRELUDE_HPP
