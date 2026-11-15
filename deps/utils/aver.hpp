// Assertion helper of the ThreadTimer suite, used verbatim so the tests read the
// same way: aver::verify(condition, "message") captures the call site itself.
#ifndef UTILS_AVER_HPP
#define UTILS_AVER_HPP

#include <source_location>
#include <string_view>
#include <concepts>
#include <iostream>
#include <cstdio>
#include <exception>


namespace aver {
struct source_msg {
    std::string_view text;
    std::source_location loc;

    template <class S>
        requires std::constructible_from<std::string_view, const S&>
    constexpr source_msg(const S& s, std::source_location l = std::source_location::current())
        : text(s), loc(l) {}
};

inline void compile_time_assertion_failed() {}

constexpr void verify(bool condition, source_msg msg = "Assertion failed") {
    if (!condition) {
        if (std::is_constant_evaluated()) {
            compile_time_assertion_failed();
        } else {
            std::string_view full_path = msg.loc.file_name();
            auto pos = full_path.find_last_of("\\/");
            std::string_view file_name =
                (pos == std::string_view::npos) ? full_path : full_path.substr(pos + 1);
            std::cerr << "[ASSERTION FAILED] " << msg.text << "\n  at [" << file_name << ":"
                      << msg.loc.line() << ":" << msg.loc.column() << " "
                      << msg.loc.function_name() << "]\n";
            std::fflush(stderr);
            std::terminate();
        }
    }
}
}  // namespace aver

#endif  // UTILS_AVER_HPP
