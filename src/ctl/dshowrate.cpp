#include "dshowrate.h"
#include "dshowratelogic.h"

#include <windows.h>
#include <dshow.h>
#include <dvdmedia.h>
#include <wrl/client.h>

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

HRESULT OpenPs5Camera(IBaseFilter** result)
{
    ComPtr<ICreateDevEnum> devices;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices));
    if (FAILED(hr)) return hr;
    ComPtr<IEnumMoniker> cameras;
    hr = devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &cameras, 0);
    if (hr != S_OK) return hr;
    ComPtr<IMoniker> camera;
    while ((hr = cameras->Next(1, camera.ReleaseAndGetAddressOf(), nullptr)) == S_OK) {
        ComPtr<IPropertyBag> bag;
        if (FAILED(camera->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&bag)))) continue;
        VARIANT name;
        VariantInit(&name);
        const bool matched = SUCCEEDED(bag->Read(L"FriendlyName", &name, nullptr)) &&
            name.vt == VT_BSTR && name.bstrVal && std::wcscmp(name.bstrVal, L"PS5 Camera") == 0;
        VariantClear(&name);
        if (matched) return camera->BindToObject(nullptr, nullptr, IID_PPV_ARGS(result));
    }
    return hr;
}

void FreeMediaType(AM_MEDIA_TYPE* media)
{
    if (media->pUnk) media->pUnk->Release();
    CoTaskMemFree(media->pbFormat);
    CoTaskMemFree(media);
}

bool IsCaptureOutputPin(IPin& pin)
{
    PIN_DIRECTION direction;
    if (pin.QueryDirection(&direction) != S_OK || direction != PINDIR_OUTPUT) return false;

    ComPtr<IKsPropertySet> properties;
    if (FAILED(pin.QueryInterface(IID_PPV_ARGS(&properties)))) return false;
    GUID category{};
    DWORD returned = 0;
    return properties->Get(AMPROPSETID_Pin, AMPROPERTY_PIN_CATEGORY, nullptr, 0,
                           &category, sizeof(category), &returned) == S_OK &&
           category == PIN_CATEGORY_CAPTURE;
}

bool IsVideoFormat(const AM_MEDIA_TYPE& media, REFGUID subtype)
{
    if (media.majortype != MEDIATYPE_Video || media.subtype != subtype || !media.pbFormat) return false;
    return (media.formattype == FORMAT_VideoInfo && media.cbFormat >= sizeof(VIDEOINFOHEADER)) ||
           (media.formattype == FORMAT_VideoInfo2 && media.cbFormat >= sizeof(VIDEOINFOHEADER2));
}

std::optional<std::uint32_t> FindRate(IBaseFilter& camera, REFGUID subtype, unsigned fps)
{
    using ps5cam::dshow::AcceptsFullHd;
    using ps5cam::dshow::CompatibleRate;
    using ps5cam::dshow::kRateScale;

    ComPtr<IEnumPins> pins;
    if (FAILED(camera.EnumPins(&pins))) return std::nullopt;
    std::optional<std::uint32_t> fallback;
    ComPtr<IPin> pin;
    while (pins->Next(1, pin.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        const bool capturePin = IsCaptureOutputPin(*pin.Get());
        ComPtr<IAMStreamConfig> config;
        if (!capturePin || FAILED(pin.As(&config))) continue;
        int count = 0, size = 0;
        if (FAILED(config->GetNumberOfCapabilities(&count, &size)) ||
            size < static_cast<int>(sizeof(VIDEO_STREAM_CONFIG_CAPS)))
            continue;
        std::vector<BYTE> buffer(size);
        for (int i = 0; i < count; ++i) {
            AM_MEDIA_TYPE* media = nullptr;
            const HRESULT hr = config->GetStreamCaps(i, &media, buffer.data());
            const std::unique_ptr<AM_MEDIA_TYPE, decltype(&FreeMediaType)> type(media, FreeMediaType);
            if (hr != S_OK || !type || !IsVideoFormat(*type, subtype)) continue;
            VIDEO_STREAM_CONFIG_CAPS caps{};
            std::memcpy(&caps, buffer.data(), sizeof(caps));
            if (!AcceptsFullHd(capturePin, caps.MinOutputSize.cx, caps.MinOutputSize.cy,
                               caps.MaxOutputSize.cx, caps.MaxOutputSize.cy))
                continue;
            const auto rate = CompatibleRate(fps, caps.MinFrameInterval, caps.MaxFrameInterval);
            if (rate == fps * kRateScale) return rate;
            if (rate && !fallback) fallback = rate;
        }
    }
    return fallback;
}

}  // namespace

int DShowRateCommand(int argc, wchar_t** argv)
{
    using ps5cam::dshow::kRateScale;

    unsigned fps = 0;
    if (argc >= 1 && std::wcscmp(argv[0], L"30") == 0) fps = 30;
    if (argc >= 1 && std::wcscmp(argv[0], L"60") == 0) fps = 60;
    const bool yuy2 = argc == 2 && std::wcscmp(argv[1], L"yuy2") == 0;
    if (!fps || argc > 2 || (argc == 2 && !yuy2 && std::wcscmp(argv[1], L"nv12") != 0)) {
        std::fprintf(stderr, "Usage: ps5cam-ctl dshow-rate 30|60 [nv12|yuy2]\n");
        return 2;
    }

    const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init)) {
        std::fprintf(stderr, "Could not initialize DirectShow (0x%08lX).\n", static_cast<unsigned long>(init));
        return 1;
    }
    ComPtr<IBaseFilter> camera;
    const HRESULT hr = OpenPs5Camera(&camera);
    const auto rate = camera ? FindRate(*camera.Get(), yuy2 ? MEDIASUBTYPE_YUY2 : MEDIASUBTYPE_NV12, fps)
                             : std::nullopt;
    camera.Reset();
    CoUninitialize();

    if (hr == S_FALSE) {
        std::fprintf(stderr, "PS5 Camera was not found in DirectShow. dshow-rate requires the PS5 Camera device "
                             "(device MFT). The optional virtual camera is unsupported.\n");
    } else if (FAILED(hr)) {
        std::fprintf(stderr, "Could not query PS5 Camera in DirectShow (0x%08lX).\n",
            static_cast<unsigned long>(hr));
    } else if (!rate) {
        std::fprintf(stderr, "No compatible DirectShow rate for PS5 Camera at 1920x1080 %u fps %s.\n",
            fps, yuy2 ? "YUY2" : "NV12");
    } else {
        const auto whole = *rate / kRateScale;
        const auto fraction = *rate % kRateScale;
        if (fraction) std::printf("%u.%04u\n", whole, fraction);
        else std::printf("%u\n", whole);
        return 0;
    }
    return 1;
}
