#include "window/log_view.h"

#include <algorithm>
#include <windowsx.h>

namespace {
constexpr int kMaxText = 512 * 1024;
constexpr int kRetainedText = 384 * 1024;
constexpr int kMaxLine = 16 * 1024;

std::wstring LogLine(std::wstring_view text) {
    // Bound the text passed to the control, even if one backend line is enormous.
    std::wstring line(text.substr(0, kMaxLine - 3));
    if (text.size() > line.size()) {
        if (IS_HIGH_SURROGATE(line.back())) line.pop_back();
        line.push_back(L'…');
    }
    for (auto& ch : line) {
        if (ch == L'\r' || ch == L'\n') ch = L' ';
        if (ch == L'\0') ch = L'\ufffd';
    }
    line += L"\r\n";
    return line;
}

int MovedOffset(int offset, int first, int last, int length) {
    if (offset <= first) return offset;
    if (offset >= last) return offset + length - (last - first);
    return first + std::min(offset - first, length);
}
}

void CLogView::CreateLog(HWND parent) {
    CreateEx(0, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP |
        WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_NOHIDESEL,
        0, 0, 0, 0, parent, nullptr);
    LimitText(kMaxText + kRetainedText);
    SetMargins(6, 6);
}

size_t CLogView::AppendLine(std::wstring_view text, LogLevel level) {
    const size_t id = first_record_id_ + records_.size();
    auto& record = records_.emplace_back(Record{LogLine(text), level, std::nullopt});
    record_chars_ += record.text.size();
    if (level >= level_) record.visible_id = AppendVisible(record.text);
    TrimHistory();
    return id;
}

size_t CLogView::AppendVisible(const std::wstring& text) {
    const size_t id = first_id_ + line_ends_.size();
    const size_t end = line_ends_.empty() ? first_offset_ : line_ends_.back();
    const int length = static_cast<int>(end - first_offset_);
    line_ends_.push_back(end + text.size());
    ReplaceText(length, length, text);
    return id;
}

bool CLogView::ReplaceLine(size_t id, std::wstring_view text) {
    if (id < first_record_id_ || id - first_record_id_ >= records_.size()) return false;
    auto& record = records_[id - first_record_id_];
    record_chars_ -= record.text.size();
    record.text = LogLine(text);
    record_chars_ += record.text.size();
    if (record.visible_id) {
        const size_t index = *record.visible_id - first_id_;
        const size_t start = index == 0 ? first_offset_ : line_ends_[index - 1];
        const size_t old_length = line_ends_[index] - start;
        for (size_t i = index; i < line_ends_.size(); ++i) {
            line_ends_[i] = line_ends_[i] - old_length + record.text.size();
        }
        const int first = static_cast<int>(start - first_offset_);
        ReplaceText(first, first + static_cast<int>(old_length), record.text, true);
    }
    TrimHistory();
    return true;
}

void CLogView::SetLevel(LogLevel level) {
    if (level == level_) return;
    level_ = level;
    std::wstring visible_text;
    visible_text.reserve(record_chars_);
    line_ends_.clear();
    first_id_ = first_offset_ = 0;
    for (auto& record : records_) {
        record.visible_id.reset();
        if (record.level < level_) continue;
        record.visible_id = line_ends_.size();
        visible_text += record.text;
        line_ends_.push_back(visible_text.size());
    }
    const bool visible = IsWindowVisible() != FALSE;
    if (visible) SetRedraw(FALSE);
    SetWindowText(visible_text.c_str());
    SendMessage(WM_VSCROLL, SB_BOTTOM, 0);
    if (visible) {
        SetRedraw(TRUE);
        ::RedrawWindow(GetHwnd(), nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE);
    }
}

void CLogView::ReplaceText(int first, int last, const std::wstring& text, bool replace_line) {
    int selection_start = 0;
    int selection_end = 0;
    GetSel(selection_start, selection_end);

    const int first_visible_line = GetFirstVisibleLine();
    const int visible_start = LineIndex(first_visible_line);
    const int line_count = replace_line ? GetLineCount() : 0;
    SCROLLINFO scroll{sizeof(scroll), SIF_PAGE | SIF_POS | SIF_RANGE};
    const bool has_scroll = ::GetScrollInfo(GetHwnd(), SB_VERT, &scroll) != FALSE;
    const bool following = selection_start == selection_end && ::GetCapture() != GetHwnd() &&
        (!has_scroll || scroll.nPos + static_cast<int>(scroll.nPage) >= scroll.nMax);

    // The native edit otherwise paints the temporary selection, the replacement, and
    // the restored scroll position separately. Don't toggle redraw on a hidden page.
    const bool visible = IsWindowVisible() != FALSE;
    HRGN prior_update = visible && replace_line ? ::CreateRectRgn(0, 0, 0, 0) : nullptr;
    const int update_kind = prior_update ? ::GetUpdateRgn(GetHwnd(), prior_update, FALSE) : ERROR;
    if (visible) SetRedraw(FALSE);
    SetSel(first, last, FALSE);
    // The edit control permits programmatic replacement when read-only.
    ReplaceSel(text.c_str(), FALSE);
    const int length = static_cast<int>(text.size());
    SetSel(MovedOffset(selection_start, first, last, length),
           MovedOffset(selection_end, first, last, length), FALSE);

    const bool same_wrap = replace_line && line_count == GetLineCount();
    if (following) {
        if (!same_wrap || GetFirstVisibleLine() != first_visible_line) {
            SendMessage(WM_VSCROLL, SB_BOTTOM, 0);
        }
    } else {
        const int offset = MovedOffset(visible_start, first, last, length);
        const int target_line = LineFromChar(offset);
        const int delta = target_line - GetFirstVisibleLine();
        if (delta) LineScroll(delta);
    }
    if (!visible) return;

    SetRedraw(TRUE);
    if (same_wrap && update_kind != ERROR && GetFirstVisibleLine() == first_visible_line) {
        // Re-enabling redraw invalidates the entire native EDIT. Keep any pre-existing
        // damage and only invalidate the visual lines changed by this replacement.
        ::ValidateRect(GetHwnd(), nullptr);
        if (update_kind != NULLREGION) ::InvalidateRgn(GetHwnd(), prior_update, FALSE);
        InvalidateLines(LineFromChar(first), LineFromChar(first + length - 1));
    } else {
        ::RedrawWindow(GetHwnd(), nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_NOERASE);
    }
    if (prior_update) ::DeleteObject(prior_update);
}

void CLogView::InvalidateLines(int first, int last) {
    first = std::max(first, GetFirstVisibleLine());
    if (last < first) return;

    RECT changed{};
    GetRect(changed);
    const auto first_pos = PosFromChar(static_cast<UINT>(LineIndex(first)));
    if (first_pos.y >= changed.bottom) return;

    // The next visual line, when visible, is the lower bound of the changed rows.
    // Otherwise repaint down to the bottom of the formatting rectangle.
    const int next_index = LineIndex(last + 1);
    if (next_index >= 0 && next_index < GetWindowTextLength()) {
        const auto next_pos = PosFromChar(static_cast<UINT>(next_index));
        if (next_pos.y > first_pos.y) changed.bottom = std::min(changed.bottom, next_pos.y);
    }
    changed.top = std::max(changed.top, static_cast<LONG>(first_pos.y));
    ::InvalidateRect(GetHwnd(), &changed, FALSE);
}

void CLogView::TrimHistory() {
    if (record_chars_ <= kMaxText) return;
    const size_t old_start = first_offset_;
    while (record_chars_ > kRetainedText) {
        const auto& record = records_.front();
        if (record.visible_id) {
            first_offset_ = line_ends_.front();
            line_ends_.pop_front();
            ++first_id_;
        }
        record_chars_ -= record.text.size();
        records_.pop_front();
        ++first_record_id_;
    }
    if (first_offset_ != old_start) {
        ReplaceText(0, static_cast<int>(first_offset_ - old_start), L"");
    }
}

void CLogView::ShowCopyMenu(LPARAM lparam) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    SetFocus();
    POINT anchor{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    if (anchor.x == -1 && anchor.y == -1) {
        anchor = {8, 8};
        ::ClientToScreen(GetHwnd(), &anchor);
    }

    int first = 0;
    int last = 0;
    GetSel(first, last);
    constexpr int copy = 1;
    constexpr int select_all = 2;
    AppendMenuW(menu, MF_STRING | (first == last ? MF_GRAYED : MF_ENABLED), copy, L"复制(&C)");
    AppendMenuW(menu, MF_STRING | (line_ends_.empty() ? MF_GRAYED : MF_ENABLED),
                select_all, L"全选(&A)");
    const int selected = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                                          anchor.x, anchor.y, GetHwnd(), nullptr);
    DestroyMenu(menu);
    if (selected == copy) SendMessage(WM_COPY, 0, 0);
    if (selected == select_all) SetSel(0, -1, FALSE);
}

LRESULT CLogView::WndProc(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_CONTEXTMENU) {
        ShowCopyMenu(lparam);
        return 0;
    }
    if (msg == WM_CHAR && wparam == 1) { // Ctrl+A
        SetSel(0, -1, FALSE);
        return 0;
    }
    return CEdit::WndProc(msg, wparam, lparam);
}
