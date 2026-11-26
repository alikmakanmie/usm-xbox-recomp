#pragma once
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace kernel::save_trace {
inline bool Enabled() {
    const char* value = std::getenv("USM_SAVE_TRACE");
    return value && std::strcmp(value, "1") == 0;
}
inline void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
inline void Log(const char* format, ...) {
    if (!Enabled()) return;
    std::fputs("[SAVE-TRACE] ", stderr);
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
    std::fputc('\n', stderr);
    std::fflush(stderr);
}
inline bool IsSavePath(const std::string& path) {
    return (path.size() > 1 && path[1] == ':' && (path[0] == 'U' || path[0] == 'u' || path[0] == 'T' || path[0] == 't')) ||
           path.find("UDATA") != std::string::npos || path.find("udata") != std::string::npos ||
           path.find("TDATA") != std::string::npos || path.find("tdata") != std::string::npos;
}
}  // namespace kernel::save_trace
