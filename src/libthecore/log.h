#pragma once
#include <string_view>
#include <source_location>

void log_init();
void log_destroy();

void _sys_err(std::string_view str, const std::source_location& src_loc = std::source_location::current());
void _sys_log(int level, std::string_view str);
bool _sys_log_enabled(int level);	// [5c-12] false: the line would not be written (level filtered)

// [2a-12] printf-style format check for sys_err/sys_log (clang/GCC; MSVC has no equivalent outside /analyze).
#if defined(__GNUC__) || defined(__clang__)
#define M2_PRINTF_FORMAT(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
// [2a-16] The function returns a translation of its format string argument (LC_TEXT): the
// compiler checks the literal passed in against the arguments of the printf-like caller.
#define M2_FORMAT_ARG(fmt_index) __attribute__((format_arg(fmt_index)))
#else
#define M2_PRINTF_FORMAT(fmt_index, args_index)
#define M2_FORMAT_ARG(fmt_index)
#endif

std::string_view _format(const char * fmt, ...) M2_PRINTF_FORMAT(1, 2);

#define sys_err(fmt, ...) _sys_err(_format(fmt __VA_OPT__(, __VA_ARGS__)))
// [5c-12] The line is formatted only if its level is written at all (release: level 0 only).
// Checked in 5c: no sys_log call with a level other than 0 has arguments with side effects.
#define sys_log(level, fmt, ...) (_sys_log_enabled(level) ? _sys_log(level, _format(fmt __VA_OPT__(, __VA_ARGS__))) : (void) 0)
