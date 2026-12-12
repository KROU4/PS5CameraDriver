#include "latency.h"

#include <windows.h>
#include <cfgmgr32.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string>

#include "../common/frameclock.h"
#include "../common/latencyreader.h"
#include "../common/vcamreg.h"
#include "doctorlogic.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr uint32_t kWarmupFrames = 30;

class MfRuntime {
public:
    HRESULT Start()
    {
        m_com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(m_com) && m_com != RPC_E_CHANGED_MODE) return m_com;
        m_mf = MFStartup(MF_VERSION);
        return m_mf;
    }
    ~MfRuntime()
    {
        if (SUCCEEDED(m_mf)) MFShutdown();
        if (SUCCEEDED(m_com)) CoUninitialize();
    }

private:
    HRESULT m_com = E_FAIL;
    HRESULT m_mf = E_FAIL;
};

class MediaSource {
public:
    IMFMediaSource** Put() { return &m_source; }
    IMFMediaSource* Get() const { return m_source.Get(); }
    ~MediaSource()
    {
        if (m_source) m_source->Shutdown();
    }

private:
    ComPtr<IMFMediaSource> m_source;
};

bool ParseUnsigned(const wchar_t* text, uint32_t minimum, uint32_t maximum, uint32_t* result)
{
    if (!text || !*text || *text == L'-') return false;
    for (const wchar_t* p = text; *p; ++p)
        if (*p < L'0' || *p > L'9') return false;
    wchar_t* end = nullptr;
    errno = 0;
    const unsigned long long value = std::wcstoull(text, &end, 10);
    if (errno == ERANGE || !end || *end || value < minimum || value > maximum) return false;
    *result = static_cast<uint32_t>(value);
    return true;
}

HRESULT OpenCameraLink(const std::wstring& link, MediaSource* source)
{
    if (link.empty()) return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 2);
    if (SUCCEEDED(hr))
        hr = attributes->SetGUID(
            MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    if (SUCCEEDED(hr))
        hr = attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, link.c_str());
    if (SUCCEEDED(hr)) hr = MFCreateDeviceSource(attributes.Get(), source->Put());
    return hr;
}

HRESULT OpenPhysicalCamera(MediaSource* source)
{
    return OpenCameraLink(ps5cam::FindPhysicalCameraLink(), source);
}

HRESULT CreateReader(MediaSource& source, IMFSourceReaderCallback* callback, IMFSourceReader** reader)
{
    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 3);
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, FALSE);
    if (SUCCEEDED(hr)) hr = attributes->SetUINT32(MF_READWRITE_DISABLE_CONVERTERS, TRUE);
    if (SUCCEEDED(hr) && callback) hr = attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback);
    if (SUCCEEDED(hr)) hr = MFCreateSourceReaderFromMediaSource(source.Get(), attributes.Get(), reader);
    return hr;
}

HRESULT SelectVideoStream(IMFSourceReader* reader)
{
    HRESULT hr = reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    if (SUCCEEDED(hr)) hr = reader->SetStreamSelection(kVideoStream, TRUE);
    return hr;
}

bool Is1080p60(IMFMediaType* type)
{
    UINT32 width = 0, height = 0, numerator = 0, denominator = 0;
    GUID major = {}, subtype = {};
    return type && SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Video &&
           SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) &&
           (subtype == MFVideoFormat_NV12 || subtype == MFVideoFormat_YUY2) &&
           SUCCEEDED(MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height)) && width == 1920 && height == 1080 &&
           SUCCEEDED(MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &numerator, &denominator)) && denominator &&
           numerator >= uint64_t(59) * denominator && numerator <= uint64_t(61) * denominator;
}

HRESULT Select1080p60(IMFSourceReader* reader, IMFMediaType** selected)
{
    ComPtr<IMFMediaType> yuy2;
    for (DWORD index = 0;; ++index) {
        ComPtr<IMFMediaType> type;
        const HRESULT hr = reader->GetNativeMediaType(kVideoStream, index, &type);
        if (hr == MF_E_NO_MORE_TYPES) break;
        if (FAILED(hr)) return hr;
        if (Is1080p60(type.Get())) {
            GUID subtype = {};
            if (SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) && subtype == MFVideoFormat_NV12) {
                *selected = type.Detach();
                return S_OK;
            }
            if (!yuy2) yuy2 = type;
        }
    }
    if (yuy2) {
        *selected = yuy2.Detach();
        return S_OK;
    }
    return MF_E_INVALIDMEDIATYPE;
}

void PrintSummary(const char* name, const ps5cam::latency::Series& series)
{
    const auto summary = series.Summarize();
    if (!summary) {
        std::printf("%-24s unavailable\n", name);
        return;
    }
    std::printf("%-24s n=%zu mean=%.3f p50=%.3f p95=%.3f max=%.3f ms\n", name, summary->count,
        summary->mean, summary->p50, summary->p95, summary->maximum);
}

void CsvOptional(FILE* file, const std::optional<uint64_t>& value)
{
    if (value) std::fprintf(file, "%llu", static_cast<unsigned long long>(*value));
}

void CsvOptional(FILE* file, const std::optional<double>& value)
{
    if (value) std::fprintf(file, "%.6f", *value);
}

struct Measurements {
    ps5cam::latency::Series deviceToReader;
    ps5cam::latency::Series driverToReader;
    ps5cam::latency::Series processing;
    ps5cam::latency::Series queue;
    ps5cam::latency::Series transport;
    ps5cam::latency::Series gpu;
    ps5cam::latency::Series readWait;
    ps5cam::latency::Series deliveryGap;
    ps5cam::latency::SequenceGaps sequenceGaps;
    uint64_t dropped = 0;
    size_t droppedSamples = 0;
};

void Add(Measurements* all, const ps5cam::SampleLatency& sample, double readWait, std::optional<double> gap)
{
    if (sample.deviceToApp) all->deviceToReader.Add(*sample.deviceToApp);
    if (sample.driverToApp) all->driverToReader.Add(*sample.driverToApp);
    if (sample.processingSpan) all->processing.Add(*sample.processingSpan);
    if (sample.queue) all->queue.Add(*sample.queue);
    if (sample.transport) all->transport.Add(*sample.transport);
    if (sample.gpuMs) all->gpu.Add(*sample.gpuMs);
    all->readWait.Add(readWait);
    if (gap) all->deliveryGap.Add(*gap);
    all->sequenceGaps.Add(sample.sequence);
    if (sample.dropped) {
        all->dropped += *sample.dropped;
        ++all->droppedSamples;
    }
}

void WriteCsv(FILE* file, uint32_t frame, uint64_t arrival, const ps5cam::SampleLatency& sample,
    double readWait, std::optional<double> deliveryGap)
{
    if (!file) return;
    std::fprintf(file, "%u,%llu,", frame, static_cast<unsigned long long>(arrival));
    CsvOptional(file, sample.sequence);
    std::fputc(',', file);
    CsvOptional(file, sample.dropped);
    std::fputc(',', file);
    CsvOptional(file, sample.deviceTime);
    std::fputc(',', file);
    CsvOptional(file, sample.ingressTime);
    std::fputc(',', file);
    CsvOptional(file, sample.processedTime);
    std::fputc(',', file);
    CsvOptional(file, sample.deliveredTime);
    std::fputc(',', file);
    CsvOptional(file, sample.deviceToApp);
    std::fputc(',', file);
    CsvOptional(file, sample.driverToApp);
    std::fputc(',', file);
    CsvOptional(file, sample.processingSpan);
    std::fputc(',', file);
    CsvOptional(file, sample.queue);
    std::fputc(',', file);
    CsvOptional(file, sample.transport);
    std::fputc(',', file);
    CsvOptional(file, sample.gpuMs);
    std::fprintf(file, ",%.6f,", readWait);
    CsvOptional(file, deliveryGap);
    std::fputc('\n', file);
}

}  // namespace

int RunLatency(int argc, wchar_t** argv)
{
    uint32_t frames = 360;
    uint32_t consumerDelayMs = 0;
    if (argc > 3 || (argc >= 1 && !ParseUnsigned(argv[0], 1, 18'000, &frames)) ||
        (argc >= 2 && !ParseUnsigned(argv[1], 0, 1'000, &consumerDelayMs)) ||
        (argc >= 3 && (!argv[2] || !*argv[2]))) {
        std::fwprintf(stderr, L"usage: ps5cam-ctl latency [frames=360] [consumer-delay-ms=0] [csv-path]\n");
        return 1;
    }

    MfRuntime runtime;
    HRESULT hr = runtime.Start();
    if (FAILED(hr)) {
        std::fprintf(stderr, "Media Foundation startup failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 2;
    }

    MediaSource source;
    hr = OpenPhysicalCamera(&source);
    if (FAILED(hr)) {
        std::fprintf(stderr, "physical PS5 camera (05A9:058C) unavailable: 0x%08lX\n",
            static_cast<unsigned long>(hr));
        return 2;
    }

    ComPtr<IMFSourceReader> reader;
    hr = CreateReader(source, nullptr, &reader);
    if (FAILED(hr)) {
        std::fprintf(stderr, "source reader creation failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 3;
    }

    ComPtr<IMFMediaType> type;
    hr = Select1080p60(reader.Get(), &type);
    if (SUCCEEDED(hr)) hr = reader->SetCurrentMediaType(kVideoStream, nullptr, type.Get());
    if (FAILED(hr)) {
        std::fprintf(stderr, "1920x1080 at 60 fps is unavailable: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 4;
    }
    hr = SelectVideoStream(reader.Get());
    if (FAILED(hr)) {
        std::fprintf(stderr, "video stream selection failed: 0x%08lX\n", static_cast<unsigned long>(hr));
        return 4;
    }

    FILE* csv = nullptr;
    if (argc == 3) {
        const errno_t error = _wfopen_s(&csv, argv[2], L"w");
        if (error || !csv) {
            std::fwprintf(stderr, L"cannot create CSV %ls (error %d)\n", argv[2], int(error));
            return 5;
        }
        std::fprintf(csv, "frame,arrival_100ns,sequence,dropped,device_100ns,ingress_100ns,processed_100ns,"
                          "delivered_100ns,device_to_reader_ms,driver_to_reader_ms,processing_ms,queue_ms,"
                          "transport_ms,gpu_ms,read_wait_ms,delivery_gap_ms\n");
    }

    std::printf("capturing %u measured frames after %u warm-up frames at 1920x1080 60 fps; consumer delay %u ms\n",
        frames, kWarmupFrames, consumerDelayMs);
    Measurements measurements;
    uint32_t received = 0;
    uint32_t measured = 0;
    uint32_t emptyReads = 0;
    uint64_t previousArrival = 0;
    const uint64_t required = uint64_t(frames) + kWarmupFrames;
    while (received < required) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        const uint64_t readBegin = ps5cam::FrameClockNow();
        hr = reader->ReadSample(kVideoStream, 0, nullptr, &flags, nullptr, &sample);
        const uint64_t arrival = ps5cam::FrameClockNow();
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM |
                                      MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED |
                                      MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED))) {
            if (SUCCEEDED(hr)) hr = MF_E_END_OF_STREAM;
            std::fprintf(stderr, "ReadSample stopped after %u/%llu frames: 0x%08lX flags 0x%08lX\n", received,
                static_cast<unsigned long long>(required), static_cast<unsigned long>(hr),
                static_cast<unsigned long>(flags));
            if (csv) std::fclose(csv);
            return 6;
        }
        if (!sample) {
            if (++emptyReads > 300) {
                std::fprintf(stderr, "capture incomplete: 300 consecutive reads returned no frame\n");
                if (csv) std::fclose(csv);
                return 6;
            }
            continue;
        }
        emptyReads = 0;
        ++received;
        if (received > kWarmupFrames) {
            ++measured;
            const ps5cam::SampleLatency latency = ps5cam::ReadLatency(sample.Get(), arrival);
            const auto readWait = ps5cam::latency::ElapsedMs(readBegin, arrival);
            const auto gap = previousArrival ? ps5cam::latency::ElapsedMs(previousArrival, arrival) : std::nullopt;
            if (!readWait) {
                std::fprintf(stderr, "non-monotonic Media Foundation clock during capture\n");
                if (csv) std::fclose(csv);
                return 6;
            }
            Add(&measurements, latency, *readWait, gap);
            WriteCsv(csv, measured, arrival, latency, *readWait, gap);
            previousArrival = arrival;
        }
        if (consumerDelayMs) Sleep(consumerDelayMs);
    }

    if (csv && std::fclose(csv) != 0) {
        std::fprintf(stderr, "failed to finish CSV output\n");
        return 5;
    }
    if (measured != frames) {
        std::fprintf(stderr, "capture incomplete: measured %u/%u frames\n", measured, frames);
        return 6;
    }

    PrintSummary("device -> reader", measurements.deviceToReader);
    PrintSummary("driver -> reader", measurements.driverToReader);
    PrintSummary("driver processing span", measurements.processing);
    PrintSummary("driver output queue", measurements.queue);
    PrintSummary("delivery -> reader", measurements.transport);
    PrintSummary("GPU compute", measurements.gpu);
    PrintSummary("ReadSample wait", measurements.readWait);
    PrintSummary("delivery interval", measurements.deliveryGap);
    if (const auto interval = measurements.deliveryGap.Summarize(); interval && interval->mean > 0)
        std::printf("%-24s %.3f fps (n=%zu)\n", "reader frame rate", 1000.0 / interval->mean, interval->count);
    else
        std::printf("%-24s unavailable\n", "reader frame rate");
    if (measurements.droppedSamples)
        std::printf("reported dropped frames  %llu (n=%zu)\n",
            static_cast<unsigned long long>(measurements.dropped), measurements.droppedSamples);
    else
        std::printf("reported dropped frames  unavailable\n");
    const size_t comparablePairs = measurements.sequenceGaps.Pairs();
    const auto totalPairs = measured - 1;
    if (comparablePairs)
        std::printf("%-24s %llu (pairs=%zu/%u)\n", "sequence gaps",
            static_cast<unsigned long long>(measurements.sequenceGaps.Missing()), comparablePairs, totalPairs);
    else
        std::printf("%-24s unavailable (pairs=0/%u)\n", "sequence gaps", totalPairs);
    return 0;
}

namespace {

bool IsVirtualPs5Camera(const wchar_t* link)
{
    HKEY key = nullptr;
    if (CM_Open_Device_Interface_KeyW(link, KEY_QUERY_VALUE, RegDisposition_OpenExisting, &key, 0) != CR_SUCCESS)
        return false;
    wchar_t clsid[40] = {};
    DWORD bytes = sizeof(clsid);
    const LSTATUS status = RegGetValueW(key, nullptr, L"CustomCaptureSourceClsid", RRF_RT_REG_SZ, nullptr, clsid, &bytes);
    RegCloseKey(key);
    return status == ERROR_SUCCESS && _wcsicmp(clsid, ps5cam::kSourceClsidString) == 0;
}

HRESULT OpenDoctorCamera(MediaSource* source, bool* processed)
{
    const std::wstring physical = ps5cam::FindPhysicalCameraLink();
    const auto configuredMft = ps5cam::doctor::ReadConfiguredDeviceMft();
    const bool configuredVirtualCamera = configuredMft == false;
    if (!configuredVirtualCamera && ps5cam::IsDeviceMftSet()) {
        *processed = true;
        std::puts("capture endpoint: physical PS5 Camera with device MFT");
        return OpenCameraLink(physical, source);
    }

    ComPtr<IMFAttributes> attributes;
    HRESULT hr = MFCreateAttributes(&attributes, 1);
    if (SUCCEEDED(hr))
        hr = attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (SUCCEEDED(hr)) hr = MFEnumDeviceSources(attributes.Get(), &devices, &count);
    if (FAILED(hr)) return hr;
    std::wstring virtualLink;
    for (UINT32 i = 0; i < count; ++i) {
        wchar_t* link = nullptr;
        if (virtualLink.empty() &&
            SUCCEEDED(devices[i]->GetAllocatedString(
                MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, &link, nullptr)) &&
            IsVirtualPs5Camera(link))
            virtualLink = link;
        CoTaskMemFree(link);
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    if (!virtualLink.empty()) {
        *processed = true;
        std::puts("capture endpoint: PS5 Camera virtual camera");
        return OpenCameraLink(virtualLink, source);
    }
    if (!ps5cam::doctor::AllowsRawCapture(configuredMft, ps5cam::IsPhysicalCameraHidden())) {
        std::puts(configuredVirtualCamera ?
            "capture endpoint: the configured PS5 Camera virtual camera could not be verified" :
            "capture endpoint: the PS5 Camera virtual camera could not be verified and the physical camera is hidden");
        return HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED);
    }
    std::puts("capture endpoint: physical PS5 Camera (no verified PS5 processing endpoint)");
    return OpenCameraLink(physical, source);
}

struct CaptureFormat {
    GUID subtype = {};
    UINT32 width = 0, height = 0, numerator = 0, denominator = 0;
    LONG stride = 0;

    bool Read(IMFMediaType* type)
    {
        GUID major = {};
        UINT32 nominalStride = 0;
        if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &nominalStride)))
            stride = static_cast<LONG>(nominalStride);
        return SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Video &&
               SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype)) &&
               SUCCEEDED(MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &width, &height)) && width && height &&
               SUCCEEDED(MFGetAttributeRatio(type, MF_MT_FRAME_RATE, &numerator, &denominator)) &&
               numerator && denominator;
    }

    bool CanInspect() const { return subtype == MFVideoFormat_NV12 || subtype == MFVideoFormat_YUY2; }

    const char* Name() const
    {
        if (subtype == MFVideoFormat_NV12) return "NV12";
        if (subtype == MFVideoFormat_YUY2) return "YUY2";
        if (subtype == MFVideoFormat_MJPG) return "MJPG";
        return "other";
    }
};

HRESULT SelectDoctorFormat(IMFSourceReader* reader, bool processed, CaptureFormat* final)
{
    ComPtr<IMFMediaType> first, firstInspectable, preferred;
    UINT32 widest = 0;
    for (DWORD i = 0;; ++i) {
        ComPtr<IMFMediaType> type;
        const HRESULT hr = reader->GetNativeMediaType(kVideoStream, i, &type);
        if (hr == MF_E_NO_MORE_TYPES) break;
        if (FAILED(hr)) return hr;
        CaptureFormat format;
        if (!format.Read(type.Get())) continue;
        widest = (std::max)(widest, format.width);
        if (!first) first = type;
        if (!firstInspectable && format.CanInspect()) firstInspectable = type;
        if (Is1080p60(type.Get()) && (!preferred || format.subtype == MFVideoFormat_NV12))
            preferred = type;
    }
    if (!processed && widest && widest <= 640)
        std::puts("capture formats: the raw camera offers at most 640 pixels across, consistent with USB 2.0 fallback");
    const auto& choice = preferred ? preferred : firstInspectable ? firstInspectable : first;
    if (!choice) return MF_E_INVALIDMEDIATYPE;
    HRESULT hr = reader->SetCurrentMediaType(kVideoStream, nullptr, choice.Get());
    ComPtr<IMFMediaType> actual;
    if (SUCCEEDED(hr)) hr = reader->GetCurrentMediaType(kVideoStream, &actual);
    if (SUCCEEDED(hr) && !final->Read(actual.Get())) return MF_E_INVALIDMEDIATYPE;
    return hr;
}

struct CaptureRead {
    HRESULT status = E_FAIL;
    DWORD flags = 0;
    uint64_t arrival = 0;
    ComPtr<IMFSample> sample;
};

class DoctorReaderCallback final : public Microsoft::WRL::RuntimeClass<
                                       Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                       IMFSourceReaderCallback> {
public:
    HRESULT RuntimeClassInitialize()
    {
        m_ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        return m_ready ? S_OK : HRESULT_FROM_WIN32(GetLastError());
    }

    ~DoctorReaderCallback() { if (m_ready) CloseHandle(m_ready); }

    STDMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG, IMFSample* sample) override
    {
        const auto arrival = ps5cam::FrameClockNow();
        std::lock_guard lock(m_mutex);
        m_result = {status, flags, arrival, sample};
        SetEvent(m_ready);
        return S_OK;
    }

    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

    HRESULT Read(IMFSourceReader* reader, DWORD timeout, CaptureRead* result)
    {
        HRESULT hr = reader->ReadSample(kVideoStream, 0, nullptr, nullptr, nullptr, nullptr);
        if (FAILED(hr)) return hr;
        const DWORD wait = WaitForSingleObject(m_ready, timeout);
        if (wait == WAIT_TIMEOUT) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        if (wait != WAIT_OBJECT_0) return HRESULT_FROM_WIN32(GetLastError());
        std::lock_guard lock(m_mutex);
        *result = std::move(m_result);
        return result->status;
    }

private:
    HANDLE m_ready = nullptr;
    std::mutex m_mutex;
    CaptureRead m_result;
};

void InspectLuma(const BYTE* begin, size_t length, const BYTE* top, LONG pitch, const CaptureFormat& format,
    ps5cam::doctor::BlackFrames* frames)
{
    if (!begin || !top || top < begin || !pitch) return;
    const uint64_t step = format.subtype == MFVideoFormat_YUY2 ? 2 : 1;
    const uint64_t rowBytes = step * format.width;
    const int64_t stride = pitch;
    const uint64_t rowStride = stride < 0 ? -stride : stride;
    const uint64_t offset = top - begin;
    if (rowStride < rowBytes || offset > length) return;
    const uint64_t lastRowDistance = rowStride * (format.height - 1);
    if ((stride < 0 && lastRowDistance > offset) ||
        (stride > 0 && lastRowDistance > length - offset) ||
        rowBytes > length - offset - (stride > 0 ? lastRowDistance : 0))
        return;

    unsigned dark = 0;
    constexpr unsigned cols = 16, rows = 12;
    for (unsigned y = 0; y < rows; ++y) {
        const auto row = top + stride * (int64_t(2 * y + 1) * format.height / (2 * rows));
        for (unsigned x = 0; x < cols; ++x)
            dark += row[step * (uint64_t(2 * x + 1) * format.width / (2 * cols))] <= 24;
    }
    frames->Add(dark, rows * cols);
}

void InspectFrame(IMFSample* sample, const CaptureFormat& format, ps5cam::doctor::BlackFrames* frames)
{
    ComPtr<IMFMediaBuffer> buffer;
    if (!format.CanInspect() || FAILED(sample->GetBufferByIndex(0, &buffer))) return;
    ComPtr<IMF2DBuffer2> surface;
    BYTE* top = nullptr;
    BYTE* begin = nullptr;
    DWORD length = 0;
    LONG stride = 0;
    if (SUCCEEDED(buffer.As(&surface)) &&
        SUCCEEDED(surface->Lock2DSize(MF2DBuffer_LockFlags_Read, &top, &stride, &begin, &length))) {
        InspectLuma(begin, length, top, stride, format, frames);
        surface->Unlock2D();
        return;
    }
    if (format.stride < 0 || FAILED(buffer->Lock(&begin, nullptr, &length))) return;
    const uint64_t packedStride = uint64_t(format.width) * (format.subtype == MFVideoFormat_YUY2 ? 2 : 1);
    if (packedStride <= LONG_MAX)
        InspectLuma(begin, length, begin, format.stride ? format.stride : static_cast<LONG>(packedStride),
            format, frames);
    buffer->Unlock();
}

int CaptureError(const char* stage, HRESULT hr)
{
    std::printf("capture: %s failed (0x%08lX)\n", stage, static_cast<unsigned long>(hr));
    if (hr == E_ACCESSDENIED || hr == MF_E_CAMERA_PRIVACY_NOT_ALLOWED)
        std::puts("capture hint: check Windows camera access for desktop apps and any administrator policy");
    else if (hr == MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED || hr == HRESULT_FROM_WIN32(ERROR_BUSY) ||
             hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION))
        std::puts("capture hint: another application may be using the camera");
    else if (hr == MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED || hr == HRESULT_FROM_WIN32(ERROR_DEVICE_NOT_CONNECTED))
        std::puts("capture hint: the PS5 camera or its configured video endpoint is unavailable");
    else if (hr == MF_E_REBOOT_REQUIRED)
        std::puts("capture hint: Windows reports that the camera stack needs a restart");
    else if (hr == HRESULT_FROM_WIN32(ERROR_TIMEOUT) || hr == MF_E_HW_MFT_FAILED_START_STREAMING)
        std::puts("capture hint: check the USB link and try a direct USB 3.x port; another app may also be using the camera");
    else if (hr == MF_E_INVALIDMEDIATYPE)
        std::puts("capture hint: the endpoint did not accept a native format; check the USB link and component versions");
    return 3;
}

void PrintSpan(const char* name, const std::optional<double>& span)
{
    if (span) std::printf("%s %.3f ms", name, *span);
    else std::printf("%s unavailable", name);
}

void PrintDelayTail(const char* name, const ps5cam::doctor::DelayTail& tail, bool startsAtDevice)
{
    if (!tail.observed) {
        std::printf("%s over 100 ms and per-stage timing: unavailable\n", name);
        return;
    }
    std::printf("%s over 100 ms: %u/%u frames with comparable timestamps\n", name, tail.over100ms, tail.observed);
    std::printf("worst %s frame: %.3f ms (", name, *tail.Delay(tail.worst));
    if (startsAtDevice) {
        const auto& worst = tail.worst;
        const auto beforeDriver = worst.deviceTime && worst.ingressTime && worst.driverToApp ?
            ps5cam::latency::ElapsedMs(*worst.deviceTime, *worst.ingressTime) : std::nullopt;
        PrintSpan("device -> driver", beforeDriver);
        std::printf(", ");
    }
    PrintSpan("processing", tail.worst.processingSpan);
    std::printf(", ");
    PrintSpan("queue", tail.worst.queue);
    std::printf(", ");
    PrintSpan("delivery -> reader", tail.worst.transport);
    std::printf(")\n");
}

}  // namespace

int RunDoctorCapture()
{
    DWORD recording = 0, bytes = sizeof(recording);
    const LSTATUS status = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\PS5Camera\\Debug", L"RecordFrames",
        RRF_RT_REG_DWORD, nullptr, &recording, &bytes);
    if (recording || (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND)) {
        std::puts("capture: skipped because an existing driver recording request is pending or could not be checked");
        return 3;
    }
    MfRuntime runtime;
    HRESULT hr = runtime.Start();
    if (FAILED(hr)) return CaptureError("Media Foundation startup", hr);
    MediaSource source;
    bool processed = false;
    hr = OpenDoctorCamera(&source, &processed);
    if (FAILED(hr)) return CaptureError("opening PS5 Camera", hr);

    ComPtr<DoctorReaderCallback> callback;
    hr = Microsoft::WRL::MakeAndInitialize<DoctorReaderCallback>(&callback);
    ComPtr<IMFSourceReader> reader;
    if (SUCCEEDED(hr)) hr = CreateReader(source, callback.Get(), &reader);
    if (FAILED(hr)) return CaptureError("creating the source reader", hr);
    CaptureFormat format;
    hr = SelectDoctorFormat(reader.Get(), processed, &format);
    if (SUCCEEDED(hr)) hr = SelectVideoStream(reader.Get());
    if (FAILED(hr)) return CaptureError("negotiating the video format", hr);
    const double nominalFps = double(format.numerator) / format.denominator;
    std::printf("capture format: %ux%u %s @ %.3f fps (%u/%u)\n", format.width, format.height, format.Name(),
        nominalFps, format.numerator, format.denominator);
    std::fflush(stdout);

    constexpr unsigned warmupFrames = 8, maxFrames = 120;
    unsigned received = 0, measured = 0, streamTicks = 0, stalls = 0, discontinuities = 0;
    uint64_t start = 0, previous = 0;
    Measurements measurements;
    ps5cam::doctor::BlackFrames black;
    ps5cam::doctor::DelayTail driverTail;
    ps5cam::doctor::DelayTail deviceTail(ps5cam::doctor::DelayOrigin::Device);
    const ULONGLONG deadline = GetTickCount64() + 6'500;
    ULONGLONG until = GetTickCount64();
    while (measured < maxFrames && until < deadline) {
        const DWORD timeout = static_cast<DWORD>((std::min<ULONGLONG>)(deadline - until, received ? 1'500 : 4'500));
        CaptureRead read;
        const uint64_t before = ps5cam::FrameClockNow();
        hr = callback->Read(reader.Get(), timeout, &read);
        if (FAILED(hr)) break;
        if (read.flags & MF_SOURCE_READERF_ERROR) {
            hr = E_FAIL;
            break;
        }
        if (read.flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            hr = MF_E_END_OF_STREAM;
            break;
        }
        if (read.flags & (MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED | MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)) {
            hr = MF_E_INVALIDMEDIATYPE;
            break;
        }
        if (received >= warmupFrames && (read.flags & MF_SOURCE_READERF_STREAMTICK)) ++streamTicks;
        if (read.sample && ++received > warmupFrames) {
            ++measured;
            if (!start) start = read.arrival;
            const auto gap = previous ? ps5cam::latency::ElapsedMs(previous, read.arrival) : std::nullopt;
            const auto wait = ps5cam::latency::ElapsedMs(before, read.arrival);
            if (gap && *gap >= 2000 / nominalFps) ++stalls;
            const auto frameLatency = ps5cam::ReadLatency(read.sample.Get(), read.arrival);
            Add(&measurements, frameLatency, wait.value_or(0), gap);
            driverTail.Add(frameLatency);
            deviceTail.Add(frameLatency);
            UINT32 discontinuity = 0;
            if (SUCCEEDED(read.sample->GetUINT32(MFSampleExtension_Discontinuity, &discontinuity)) && discontinuity)
                ++discontinuities;
            InspectFrame(read.sample.Get(), format, &black);
            previous = read.arrival;
        }
        until = GetTickCount64();
    }

    std::printf("capture frames: %u measured after %u warm-up\n", measured, (std::min)(received, warmupFrames));
    const auto duration = start ? ps5cam::latency::ElapsedMs(start, previous) : std::nullopt;
    if (measured > 1 && duration && *duration > 0) {
        const double measuredFps = 1000.0 * (measured - 1) / *duration;
        std::printf("capture rate: %.2f fps over %.2f s\n", measuredFps, *duration / 1000);
        if (measuredFps < nominalFps * 0.9) {
            std::puts("capture hint: observed delivery rate is below the negotiated frame rate");
            if (nominalFps >= 59)
                std::puts("capture hint: use dshow-rate 60 to check what a DirectShow application can negotiate");
        }
    } else std::puts("capture rate: unavailable");
    std::printf("capture gaps: %u stream ticks, %u discontinuities, %u delivery intervals >= 2 frame periods\n",
        streamTicks, discontinuities, stalls);
    if (measurements.sequenceGaps.Pairs())
        std::printf("driver sequence gaps: %llu missing (%zu comparable pairs)\n",
            static_cast<unsigned long long>(measurements.sequenceGaps.Missing()), measurements.sequenceGaps.Pairs());
    else std::puts("driver sequence gaps: unavailable");
    if (measurements.droppedSamples)
        std::printf("driver reported drops: %llu (%zu frames carried a count)\n",
            static_cast<unsigned long long>(measurements.dropped), measurements.droppedSamples);
    else std::puts("driver reported drops: unavailable");

    PrintSummary("device -> reader", measurements.deviceToReader);
    PrintSummary("driver -> reader", measurements.driverToReader);
    PrintDelayTail("device -> reader", deviceTail, true);
    PrintDelayTail("driver -> reader", driverTail, false);

    if (black.inspected)
        std::printf("black-frame check: %u/%u near-black frames (sampled luma <= 24)\n", black.nearBlack, black.inspected);
    else std::puts("black-frame check: unavailable (no readable NV12 or YUY2 frames)");
    if (black.MostlyBlack())
        std::puts("capture hint: most sampled frames are near-black; check lens cover, lighting and the camera pipeline");
    if (FAILED(hr)) return CaptureError("reading samples", hr);
    if (measured < 10) return CaptureError("receiving enough frames", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    return black.MostlyBlack() ? 4 : 0;
}
