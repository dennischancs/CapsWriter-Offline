#pragma once

#include <string>
#include <string_view>

// Windows treats backslashes immediately before a quote as escape characters.
// Double trailing backslashes so a path such as D:\ keeps its closing quote.
inline void AppendQuotedArgument(std::wstring& command, std::wstring_view argument) {
    command.push_back(L'"');
    size_t backslashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        command.append(ch == L'"' ? 2 * backslashes + 1 : backslashes, L'\\');
        command.push_back(ch);
        backslashes = 0;
    }
    command.append(2 * backslashes, L'\\');
    command.push_back(L'"');
}
