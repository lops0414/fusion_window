// fusion —— 主接口单元：只把两个分区再导出，自身不含任何项目头。
//
// 消费端只写 `import fusion;`；模块内部结构见 fusion.base.cppm / fusion.core.cppm。
//
// GMF 仍要包含 Win32 预置：:core 的 BMI 里携带了 d2d1helper.h 的内联体
// （引用命名空间级 static 的 D2D1::FloatMax）。导入方若手里没有这些定义，
// MSVC 会报 C2129「静态函数已声明但未定义」——本单元自己先文本包含一遍即可。
module;
#include "../detail/win32_prelude.hpp"
export module fusion;
export import :base;
export import :core;
