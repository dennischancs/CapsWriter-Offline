#include "renderer/d2d_renderer.h"
#include <dwrite.h>

HRESULT D2DRenderer::Initialize(HWND hwnd) {
    hwnd_ = hwnd;

    // D2D factory.
    HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_factory_);
    if (FAILED(hr)) return hr;

    // DirectWrite factory.
    hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                              reinterpret_cast<IUnknown**>(&dwrite_));
    if (FAILED(hr)) return hr;

    // WIC (placeholder — may need for icon decoding).
    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(&wic_));
    // WIC failure is non-fatal — we don't decode images in Phase 0.

    return CreateRenderTarget(hwnd);
}

HRESULT D2DRenderer::CreateRenderTarget(HWND hwnd) {
    if (!d2d_factory_) return E_FAIL;

    // Size from the window client area.
    RECT rc;
    GetClientRect(hwnd, &rc);
    D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(rc.right - rc.left),
        static_cast<UINT32>(rc.bottom - rc.top)
    );

    // DPI-aware D2D render target props.
    FLOAT dpi_x = 96.0f, dpi_y = 96.0f;
    if (auto dpi = GetDpiForWindow(hwnd)) {
        dpi_x = static_cast<FLOAT>(dpi);
        dpi_y = static_cast<FLOAT>(dpi);
    }

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED),
        dpi_x, dpi_y,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );

    return d2d_factory_->CreateHwndRenderTarget(props, D2D1::HwndRenderTargetProperties(hwnd, size), &target_);
}

HRESULT D2DRenderer::RecreateTarget(HWND hwnd) {
    if (target_) {
        target_->Release();
        target_ = nullptr;
    }
    hwnd_ = hwnd;
    return CreateRenderTarget(hwnd);
}

void D2DRenderer::BeginDraw() {
    if (target_) target_->BeginDraw();
}

HRESULT D2DRenderer::EndDraw() {
    if (!target_) return E_FAIL;
    HRESULT hr = target_->EndDraw();

    // Device lost → recreate once.
    if (hr == D2DERR_RECREATE_TARGET) {
        hr = RecreateTarget(hwnd_);
    }
    return hr;
}

void D2DRenderer::Clear(D2D1_COLOR_F color) {
    if (target_) target_->Clear(color);
}

void D2DRenderer::FillRectangle(const D2D1_RECT_F& rect, D2D1_COLOR_F color) {
    if (!target_) return;
    ComPtr<ID2D1SolidColorBrush> brush;
    target_->CreateSolidColorBrush(color, &brush);
    if (brush) target_->FillRectangle(rect, brush.get());
}

void D2DRenderer::DrawRectangle(const D2D1_RECT_F& rect, D2D1_COLOR_F color, float stroke_width) {
    if (!target_) return;
    ComPtr<ID2D1SolidColorBrush> brush;
    target_->CreateSolidColorBrush(color, &brush);
    if (brush) target_->DrawRectangle(rect, brush.get(), stroke_width);
}

void D2DRenderer::FillEllipse(const D2D1_POINT_2F& center, float radius_x, float radius_y, D2D1_COLOR_F color) {
    if (!target_) return;
    ComPtr<ID2D1SolidColorBrush> brush;
    target_->CreateSolidColorBrush(color, &brush);
    if (!brush) return;
    D2D1_ELLIPSE ellipse = D2D1::Ellipse(center, radius_x, radius_y);
    target_->FillEllipse(ellipse, brush.get());
}

void D2DRenderer::DrawEllipse(const D2D1_POINT_2F& center, float radius_x, float radius_y, D2D1_COLOR_F color, float stroke_width) {
    if (!target_) return;
    ComPtr<ID2D1SolidColorBrush> brush;
    target_->CreateSolidColorBrush(color, &brush);
    if (!brush) return;
    D2D1_ELLIPSE ellipse = D2D1::Ellipse(center, radius_x, radius_y);
    target_->DrawEllipse(ellipse, brush.get(), stroke_width);
}

void D2DRenderer::DrawText(const std::wstring& text, const std::wstring& font_family,
                           float font_size, D2D1_COLOR_F color, const D2D1_RECT_F& rect,
                           DWRITE_TEXT_ALIGNMENT align, DWRITE_PARAGRAPH_ALIGNMENT v_align) {
    if (!target_ || !dwrite_ || text.empty()) return;

    ComPtr<IDWriteTextFormat> fmt;
    HRESULT hr = dwrite_->CreateTextFormat(
        font_family.c_str(), nullptr,
        DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        font_size, L"", &fmt
    );
    if (FAILED(hr) || !fmt) return;
    fmt->SetTextAlignment(align);
    fmt->SetParagraphAlignment(v_align);

    ComPtr<IDWriteTextLayout> layout;
    hr = dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                   fmt.get(), rect.right - rect.left, rect.bottom - rect.top, &layout);
    if (FAILED(hr) || !layout) return;

    ComPtr<ID2D1SolidColorBrush> brush;
    target_->CreateSolidColorBrush(color, &brush);
    if (!brush) return;

    target_->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout.get(), brush.get());
}
