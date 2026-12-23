// COM entry points and the activation object that Windows creates from our CLSID.
#include "source/media_stream.h"

#include "core/camera_ids.h"
#include "core/frame_channel.h"

using winrt::check_hresult;
using winrt::com_ptr;

namespace deskcam {

namespace {
SourceConfig ReadConfig(IMFAttributes* a)
{
    SourceConfig c;
    wchar_t* sid = nullptr;
    UINT32 length = 0;
    check_hresult(a->GetAllocatedString(kAttrUserSid, &sid, &length));
    c.userSid.assign(sid, length);
    CoTaskMemFree(sid);

    UINT64 size = 0;
    check_hresult(a->GetUINT64(kAttrFrameSize, &size));
    c.size = { static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size) };
    if (!IsUsableFrameSize(c.size)) winrt::throw_hresult(E_INVALIDARG);
    return c;
}
}

struct Activate : winrt::implements<Activate, IMFActivate> {
    Activate() { check_hresult(MFCreateAttributes(a_.put(), 8)); }

    STDMETHODIMP ActivateObject(REFIID iid, void** out) override
    try {
        if (!out) return E_POINTER;
        *out = nullptr;
        std::lock_guard hold(lock_);
        if (!source_) source_ = winrt::make_self<MediaSource>(a_.get(), ReadConfig(a_.get()));
        return source_->QueryInterface(iid, out);
    } catch (...) {
        return winrt::to_hresult();
    }

    STDMETHODIMP ShutdownObject() override
    {
        std::lock_guard hold(lock_);
        if (source_) source_->Shutdown();
        source_ = nullptr;
        return S_OK;
    }

    STDMETHODIMP DetachObject() override
    {
        std::lock_guard hold(lock_);
        source_ = nullptr;
        return S_OK;
    }

    // IMFAttributes, all passed on.
    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return a_->GetItem(k, v); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return a_->GetItemType(k, t); }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return a_->CompareItem(k, v, r); }
    STDMETHODIMP Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* r) override { return a_->Compare(o, t, r); }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return a_->GetUINT32(k, v); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return a_->GetUINT64(k, v); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return a_->GetDouble(k, v); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return a_->GetGUID(k, v); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* n) override { return a_->GetStringLength(k, n); }
    STDMETHODIMP GetString(REFGUID k, LPWSTR v, UINT32 size, UINT32* n) override { return a_->GetString(k, v, size, n); }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* n) override { return a_->GetAllocatedString(k, v, n); }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* n) override { return a_->GetBlobSize(k, n); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* v, UINT32 size, UINT32* n) override { return a_->GetBlob(k, v, size, n); }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** v, UINT32* n) override { return a_->GetAllocatedBlob(k, v, n); }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID iid, LPVOID* v) override { return a_->GetUnknown(k, iid, v); }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return a_->SetItem(k, v); }
    STDMETHODIMP DeleteItem(REFGUID k) override { return a_->DeleteItem(k); }
    STDMETHODIMP DeleteAllItems() override { return a_->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return a_->SetUINT32(k, v); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return a_->SetUINT64(k, v); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return a_->SetDouble(k, v); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return a_->SetGUID(k, v); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return a_->SetString(k, v); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* v, UINT32 n) override { return a_->SetBlob(k, v, n); }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* v) override { return a_->SetUnknown(k, v); }
    STDMETHODIMP LockStore() override { return a_->LockStore(); }
    STDMETHODIMP UnlockStore() override { return a_->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* n) override { return a_->GetCount(n); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override { return a_->GetItemByIndex(i, k, v); }
    STDMETHODIMP CopyAllItems(IMFAttributes* to) override { return a_->CopyAllItems(to); }

private:
    std::mutex lock_;
    com_ptr<IMFAttributes> a_;
    com_ptr<MediaSource> source_;
};

struct Factory : winrt::implements<Factory, IClassFactory> {
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override
    try {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        return winrt::make_self<Activate>()->QueryInterface(iid, out);
    } catch (...) {
        return winrt::to_hresult();
    }

    STDMETHODIMP LockServer(BOOL lock) noexcept override
    {
        if (lock) ++winrt::get_module_lock();
        else --winrt::get_module_lock();
        return S_OK;
    }
};

}

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** out)
try {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (clsid != deskcam::kSourceClsid) return CLASS_E_CLASSNOTAVAILABLE;
    return winrt::make_self<deskcam::Factory>()->QueryInterface(iid, out);
} catch (...) {
    return winrt::to_hresult();
}

STDAPI DllCanUnloadNow()
{
    return winrt::get_module_lock() ? S_FALSE : S_OK;
}
