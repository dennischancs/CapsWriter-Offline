#pragma once

#include <d2d1.h>
#include <dwrite.h>
#include <windows.h>
#include <wincodec.h>
#include <memory>
#include <string>

// Windows.h #defines DrawText → DrawTextW (UNICODE). We #undef here so our
// member function name survives, and everyone else sees the real member.
#ifdef DrawText
#undef DrawText
#endif

// RAII COM pointer — auto Release() on destruction.
template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() noexcept = default;
    ComPtr(T* p) noexcept : ptr(p) {}
    ~ComPtr() noexcept { if (ptr) ptr->Release(); }

    // Non-copyable, movable.
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ComPtr(ComPtr&& other) noexcept : ptr(other.ptr) { other.ptr = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            if (ptr) ptr->Release();
            ptr = other.ptr;
            other.ptr = nullptr;
        }
        return *this;
    }

    T** operator&() { return &ptr; }
    T* operator->() const noexcept { return ptr; }
    explicit operator bool() const noexcept { return ptr != nullptr; }
    T* get() const noexcept { return ptr; }
};

class D2DRenderer {
public:
    D2DRenderer() = default;
    ~D2DRenderer() = default;

    // No copy — owns COM pointers.
    D2DRenderer(const D2DRenderer&) = delete;
    D2DRenderer& operator=(const D2DRenderer&) = delete;

    HRESULT Initialize(HWND hwnd);

    // Device lost → recreate render target.
    HRESULT RecreateTarget(HWND hwnd);

    void BeginDraw();
    HRESULT EndDraw();

    HWND hwnd() const noexcept { return hwnd_; }
    bool valid() const noexcept { return target_.get() != nullptr; }

    // Background paint.
    void Clear(D2D1_COLOR_F color);

    // Simple shapes.
    void FillRectangle(const D2D1_RECT_F& rect, D2D1_COLOR_F color);
    void DrawRectangle(const D2D1_RECT_F& rect, D2D1_COLOR_F color, float stroke_width = 1.0f);
    void FillEllipse(const D2D1_POINT_2F& center, float radius_x, float radius_y, D2D1_COLOR_F color);
    void DrawEllipse(const D2D1_POINT_2F& center, float radius_x, float radius_y, D2D1_COLOR_F color, float stroke_width = 1.0f);

    void DrawText(const std::wstring& text, const std::wstring& font_family,
                  float font_size, D2D1_COLOR_F color, const D2D1_RECT_F& rect,
                  DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_LEADING,
                  DWRITE_PARAGRAPH_ALIGNMENT v_align = DWRITE_PARAGRAPH_ALIGNMENT_NEAR);

    const ComPtr<IDWriteFactory>& dwrite() const { return dwrite_; }

    // Color helpers.
    static D2D1_COLOR_F MakeColor(float r, float g, float b, float a = 1.0f) {
        return D2D1::ColorF(r, g, b, a);
    }

private:
    HRESULT CreateRenderTarget(HWND hwnd);

    ComPtr<ID2D1Factory> d2d_factory_;
    ComPtr<ID2D1HwndRenderTarget> target_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IWICImagingFactory> wic_;

    HWND hwnd_ = nullptr;
};
