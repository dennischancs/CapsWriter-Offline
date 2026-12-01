#pragma once

#include <windows.h>
#include <ole2.h>
#include <shobjidl.h>   // IDropTarget
#include <functional>
#include <string>

// D2DDropTarget registers on a window (RegisterDragDrop) and fires OnDrop()
// with the first file path dropped.
class D2DDropTarget : public IDropTarget {
public:
    using DropCb = std::function<void(const std::wstring& path)>;

    explicit D2DDropTarget(DropCb cb);

    // IDropTarget.
    STDMETHODIMP DragEnter(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    STDMETHODIMP DragOver(DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    STDMETHODIMP DragLeave() override;
    STDMETHODIMP Drop(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;

    // IUnknown — minimal refcount.
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;

private:
    DropCb on_drop_;
    LONG ref_ = 1;
};

// RegisterDragDrop helper.
void RegisterDrop(HWND hwnd, D2DDropTarget* target);
void RevokeDrop(HWND hwnd);
