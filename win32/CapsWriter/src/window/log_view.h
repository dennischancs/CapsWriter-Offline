#pragma once

#include "wxx_setup.h"
#include "wxx_stdcontrols.h"

#include <deque>
#include <string>
#include <string_view>

class CLogView final : public Win32xx::CEdit {
public:
    void CreateLog(HWND parent);
    size_t AppendLine(std::wstring_view text);
    bool ReplaceLine(size_t id, std::wstring_view text);

private:
    LRESULT WndProc(UINT msg, WPARAM wparam, LPARAM lparam) override;
    void ShowCopyMenu(LPARAM lparam);
    void ReplaceText(int first, int last, const std::wstring& text, bool replace_line = false);
    void InvalidateLines(int first, int last);
    void TrimLog();

    // End offsets include line breaks. Offset zero moves as old lines are trimmed.
    std::deque<size_t> line_ends_;
    size_t first_id_ = 0;
    size_t first_offset_ = 0;
};
