#include "ui/drag_drop.h"
#include <windowsx.h>
#include <shellapi.h>

D2DDropTarget::D2DDropTarget(DropCb cb) : on_drop_(std::move(cb)) {}

ULONG STDMETHODCALLTYPE D2DDropTarget::AddRef() { return InterlockedIncrement(&ref_); }
ULONG STDMETHODCALLTYPE D2DDropTarget::Release() {
    ULONG r = InterlockedDecrement(&ref_);
    if (r == 0) delete this;
    return r;
}
HRESULT STDMETHODCALLTYPE D2DDropTarget::QueryInterface(REFIID riid, void** ppv) {
    if (riid == IID_IDropTarget || riid == IID_IUnknown) {
        *ppv = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

static std::wstring GetFirstFilePath(IDataObject* pDataObj) {
    FORMATETC fmt = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM stg = {};
    if (FAILED(pDataObj->GetData(&fmt, &stg))) return {};

    HDROP hDrop = reinterpret_cast<HDROP>(GlobalLock(stg.hGlobal));
    if (!hDrop) { GlobalFree(stg.hGlobal); ReleaseStgMedium(&stg); return {}; }

    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
    std::wstring first;
    if (count > 0) {
        UINT len = DragQueryFileW(hDrop, 0, nullptr, 0);
        first.resize(len + 1);
        DragQueryFileW(hDrop, 0, first.data(), len + 1);
        first.resize(len);
    }
    GlobalUnlock(stg.hGlobal);
    ReleaseStgMedium(&stg);
    return first;
}

STDMETHODIMP D2DDropTarget::DragEnter(IDataObject* pDataObj, DWORD, POINTL, DWORD* pdwEffect) {
    // Accept file drops only.
    FORMATETC fmt = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    *pdwEffect = pDataObj->QueryGetData(&fmt) == S_OK ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
}

STDMETHODIMP D2DDropTarget::DragOver(DWORD, POINTL, DWORD* pdwEffect) {
    *pdwEffect = DROPEFFECT_COPY;
    return S_OK;
}

STDMETHODIMP D2DDropTarget::DragLeave() { return S_OK; }

STDMETHODIMP D2DDropTarget::Drop(IDataObject* pDataObj, DWORD, POINTL, DWORD*) {
    if (on_drop_) on_drop_(GetFirstFilePath(pDataObj));
    return S_OK;
}

void RegisterDrop(HWND hwnd, D2DDropTarget* target) {
    RegisterDragDrop(hwnd, target);
}

void RevokeDrop(HWND hwnd) {
    RevokeDragDrop(hwnd);
}
