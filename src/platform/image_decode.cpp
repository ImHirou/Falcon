#include "falcon/assets/image_decode.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstring>

namespace falcon {
namespace {

using Microsoft::WRL::ComPtr;

// The imaging component reads the file through this stream: the bytes are already in memory.
class MemoryStream final : public IStream {
public:
    explicit MemoryStream(const std::vector<unsigned char>& bytes) : bytes_(bytes) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
        if (object == nullptr) return E_POINTER;
        if (iid == IID_IUnknown || iid == IID_IStream || iid == IID_ISequentialStream) {
            *object = static_cast<IStream*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --references_;
        if (left == 0) delete this;
        return left;
    }

    HRESULT STDMETHODCALLTYPE Read(void* buffer, ULONG count, ULONG* read) override {
        const std::size_t left = bytes_.size() - position_;
        const ULONG take = static_cast<ULONG>(std::min<std::size_t>(left, count));
        std::memcpy(buffer, bytes_.data() + position_, take);
        position_ += take;
        if (read != nullptr) *read = take;
        return take == count ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* newPosition) override {
        std::int64_t base = 0;
        if (origin == STREAM_SEEK_CUR) base = static_cast<std::int64_t>(position_);
        else if (origin == STREAM_SEEK_END) base = static_cast<std::int64_t>(bytes_.size());
        const std::int64_t target = base + move.QuadPart;
        if (target < 0 || target > static_cast<std::int64_t>(bytes_.size())) return E_INVALIDARG;
        position_ = static_cast<std::size_t>(target);
        if (newPosition != nullptr) newPosition->QuadPart = static_cast<ULONGLONG>(position_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*, ULARGE_INTEGER*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* stat, DWORD) override {
        if (stat == nullptr) return E_POINTER;
        std::memset(stat, 0, sizeof(*stat));
        stat->cbSize.QuadPart = bytes_.size();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IStream**) override { return E_NOTIMPL; }

private:
    ~MemoryStream() = default;
    const std::vector<unsigned char>& bytes_;
    std::size_t position_ = 0;
    ULONG references_ = 1;
};

}  // namespace

std::optional<Image> decodeImageWithSystem(const std::vector<unsigned char>& bytes) {
    if (bytes.empty()) return std::nullopt;
    // The imaging component is COM: this thread may not have started it (the catalogue's worker has not).
    const HRESULT started = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninitialize = SUCCEEDED(started);

    std::optional<Image> out;
    {
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
            ComPtr<IStream> stream;
            stream.Attach(new MemoryStream(bytes));  // (starts with one reference)
            ComPtr<IWICBitmapDecoder> decoder;
            if (SUCCEEDED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder))) {
                ComPtr<IWICBitmapFrameDecode> frame;
                if (SUCCEEDED(decoder->GetFrame(0, &frame))) {
                    ComPtr<IWICFormatConverter> converter;
                    if (SUCCEEDED(factory->CreateFormatConverter(&converter)) &&
                        SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeMedianCut))) {
                        UINT width = 0, height = 0;
                        if (SUCCEEDED(converter->GetSize(&width, &height)) && width > 0 && height > 0 && width <= 4096 && height <= 4096) {
                            Image image;
                            image.width = static_cast<int>(width);
                            image.height = static_cast<int>(height);
                            const UINT stride = width * 4;
                            image.rgba.resize(static_cast<std::size_t>(stride) * height);
                            if (SUCCEEDED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(image.rgba.size()), image.rgba.data()))) {
                                out = std::move(image);
                            }
                        }
                    }
                }
            }
        }
    }
    if (uninitialize) CoUninitialize();
    return out;
}

}  // namespace falcon

#else

namespace falcon {
std::optional<Image> decodeImageWithSystem(const std::vector<unsigned char>&) { return std::nullopt; }
}  // namespace falcon

#endif
