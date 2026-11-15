// fusion:base —— utils 层分区（aver 断言 / console 异步日志）
//
// 约定（与 legacy_prelude.hpp 配套）：
//   * GMF 只放 std 头，且只放到 std_prelude.hpp；
//   * <coroutine> 是本分区唯一在 purview 里包含的标准头：GMF 里的
//     std::coroutine_traits 在协程模板里查不到（C3774，MSVC 19.52），
//     所以它必须进 purview；又因为它要从这里**导出**，:core 才不会拿到第二份
//     std::coroutine_handle（两份会让协程句柄跨分区变成不同类型）。
module;
#include "../detail/std_prelude.hpp"
export module fusion:base;
export {
#include <coroutine>
#include "utils/aver.hpp"
#include "utils/console.hpp"
}
