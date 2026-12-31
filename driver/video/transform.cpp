// Synchronous Media Foundation H.264 transform. Only Annex B access units and
// packed NV12 pictures cross the boundary to the Android codec.
#define NOMINMAX
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <mfapi.h>
#include <mferror.h>
#include <mftransform.h>
#include <wmcodecdsp.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include "client.hpp"
#include "sps.hpp"

extern "C" LONG NTAPI NtFreeVirtualMemory(HANDLE, PVOID*, PSIZE_T, ULONG);

namespace pntvideo {
namespace {
using Microsoft::WRL::ComPtr;

#define CHECK_HR(expr) do { HRESULT result_ = (expr); if (FAILED(result_)) return result_; } while (0)

std::atomic<long> objects{0};

template<class Derived, class Interface>
struct Object : Interface {
    Object() { ++objects; }
    ~Object() { --objects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown) && iid != __uuidof(Interface)) {
            return E_NOINTERFACE;
        }
        *out = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG n = --refs;
        if (!n) delete static_cast<Derived*>(this);
        return n;
    }

private:
    std::atomic<ULONG> refs{1};
};

struct Size {
    UINT32 width = 0, height = 0;

    bool operator==(const Size&) const = default;
    DWORD bytes() const {
        const uint64_t pixels = uint64_t(width) * height;
        if ((width | height) & 1 || pixels > kCapacity * 2 / 3) return 0;
        return DWORD(pixels + pixels / 2);
    }
};

// Output can grow to kCapacity on the very call that changes the format.
// Give a retained sample just its picture, without pinning a full receive area.
struct PictureBuffer final : Object<PictureBuffer, IMFMediaBuffer> {
    BYTE* const data = static_cast<BYTE*>(VirtualAlloc(nullptr, kCapacity, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    DWORD capacity = kCapacity;
    std::atomic<DWORD> length{0};

    ~PictureBuffer() {
        if (data) VirtualFree(data, 0, MEM_RELEASE);
    }

    // Only while private to the decoder. PocketNT supports releasing the tail
    // of a private allocation. Fall back to a sized copy if that isn't available.
    bool trim(DWORD bytes) {
        if (capacity != kCapacity) return capacity == bytes;  // Retry after a failed delivery.
        static const DWORD page = [] {
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            return info.dwPageSize;
        }();
        const DWORD keep = (bytes + page - 1) & ~(page - 1);
        if (keep < bytes || keep > kCapacity) return false;
        void* tail = data + keep;
        SIZE_T size = kCapacity - keep;
        if (size && NtFreeVirtualMemory(GetCurrentProcess(), &tail, &size, MEM_RELEASE) < 0) return false;
        capacity = bytes;
        length = bytes;
        return true;
    }

    HRESULT STDMETHODCALLTYPE Lock(BYTE** out, DWORD* maximum, DWORD* current) override {
        if (!out) return E_POINTER;
        *out = data;
        if (maximum) *maximum = capacity;
        if (current) *current = length;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Unlock() override { return S_OK; }  // Stable until the last Release.
    HRESULT STDMETHODCALLTYPE GetCurrentLength(DWORD* out) override {
        if (!out) return E_POINTER;
        *out = length;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCurrentLength(DWORD bytes) override {
        if (bytes > capacity) return E_INVALIDARG;
        length = bytes;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMaxLength(DWORD* out) override {
        if (!out) return E_POINTER;
        *out = capacity;
        return S_OK;
    }
};

HRESULT copy_type(IMFMediaType* type, IMFMediaType** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    ComPtr<IMFMediaType> copy;
    CHECK_HR(MFCreateMediaType(&copy));
    CHECK_HR(type->CopyAllItems(copy.Get()));
    *out = copy.Detach();
    return S_OK;
}

bool video_type(IMFMediaType* type, GUID& subtype) {
    GUID major;
    return SUCCEEDED(type->GetGUID(MF_MT_MAJOR_TYPE, &major)) && major == MFMediaType_Video &&
           SUCCEEDED(type->GetGUID(MF_MT_SUBTYPE, &subtype));
}

HRESULT sequence_header(IMFMediaType* type, std::vector<uint8_t>& config, unsigned& length) {
    UINT32 n = 0;
    HRESULT hr = type->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &n);
    if (hr == MF_E_ATTRIBUTENOTFOUND || (SUCCEEDED(hr) && !n)) return S_OK;  // in-band SPS/PPS
    if (FAILED(hr) || n > kCapacity) return MF_E_INVALIDMEDIATYPE;
    std::vector<uint8_t> header(n);
    CHECK_HR(type->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), n, &n));
    if (avcc_header(header.data(), n, config, length)) return S_OK;
    // MPEG2VIDEOINFO can also contain just the length-prefixed parameter sets.
    if (annex_b(header.data(), n, config, 2) || annex_b(header.data(), n, config, 4)) return S_OK;
    return MF_E_INVALIDMEDIATYPE;
}

// Standalone SPS/PPS packets do not produce a frame. Stop at the first VCL NAL
// so we don't scan a whole picture to identify an unmarked IDR.
unsigned first_slice(const std::vector<uint8_t>& packet) {
    for (size_t i = 3; i < packet.size(); ++i) {
        if (packet[i - 1] != 1 || packet[i - 2] || packet[i - 3]) continue;
        unsigned kind = packet[i] & 31;
        if ((kind >= 1 && kind <= 5) || (kind >= 19 && kind <= 21)) return kind;
    }
    return 0;
}

HRESULT nv12_type(IMFMediaType* input, Size size, IMFMediaType** out) {
    ComPtr<IMFMediaType> type;
    CHECK_HR(MFCreateMediaType(&type));
    CHECK_HR(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    CHECK_HR(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    CHECK_HR(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, size.width, size.height));
    CHECK_HR(type->SetUINT32(MF_MT_DEFAULT_STRIDE, size.width));
    CHECK_HR(type->SetUINT32(MF_MT_SAMPLE_SIZE, size.bytes()));
    CHECK_HR(type->SetUINT32(MF_MT_COMPRESSED, FALSE));
    CHECK_HR(type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE));
    CHECK_HR(type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
    CHECK_HR(type->SetUINT32(MF_MT_INTERLACE_MODE, MFGetAttributeUINT32(input, MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive)));
    CHECK_HR(type->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, MFGetAttributeUINT64(input, MF_MT_PIXEL_ASPECT_RATIO, PackSize(1, 1))));
    UINT64 rate;
    if (SUCCEEDED(input->GetUINT64(MF_MT_FRAME_RATE, &rate))) CHECK_HR(type->SetUINT64(MF_MT_FRAME_RATE, rate));
    for (const GUID* key : {&MF_MT_VIDEO_PRIMARIES, &MF_MT_TRANSFER_FUNCTION, &MF_MT_YUV_MATRIX, &MF_MT_VIDEO_NOMINAL_RANGE,
                            &MF_MT_VIDEO_CHROMA_SITING, &MF_MT_VIDEO_LIGHTING, &MF_MT_VIDEO_ROTATION}) {
        UINT32 value;
        if (SUCCEEDED(input->GetUINT32(*key, &value))) CHECK_HR(type->SetUINT32(*key, value));
    }
    // A crop rectangle in the original coordinate space is invalid after a resolution change.
    if (MFGetAttributeUINT64(input, MF_MT_FRAME_SIZE, 0) == PackSize(size.width, size.height)) {
        for (const GUID* key : {&MF_MT_GEOMETRIC_APERTURE, &MF_MT_MINIMUM_DISPLAY_APERTURE, &MF_MT_PAN_SCAN_APERTURE}) {
            BYTE area[sizeof(MFVideoArea)];
            UINT32 n;
            if (SUCCEEDED(input->GetBlob(*key, area, sizeof area, &n)) && n == sizeof area) CHECK_HR(type->SetBlob(*key, area, n));
        }
        UINT32 pan;
        if (SUCCEEDED(input->GetUINT32(MF_MT_PAN_SCAN_ENABLED, &pan))) CHECK_HR(type->SetUINT32(MF_MT_PAN_SCAN_ENABLED, pan));
    }
    *out = type.Detach();
    return S_OK;
}

struct Decoder final : Object<Decoder, IMFTransform> {
    ~Decoder() { close(); }

    HRESULT initialize() {
        CHECK_HR(MFCreateAttributes(&attributes_, 5));
        CHECK_HR(MFCreateAttributes(&input_attributes_, 1));
        CHECK_HR(MFCreateAttributes(&output_attributes_, 1));
        CHECK_HR(attributes_->SetUINT32(MF_TRANSFORM_ASYNC, FALSE));
        CHECK_HR(attributes_->SetUINT32(MF_SA_D3D_AWARE, FALSE));
        CHECK_HR(attributes_->SetUINT32(MF_SA_D3D11_AWARE, FALSE));
        CHECK_HR(attributes_->SetGUID(MF_TRANSFORM_CATEGORY_Attribute, MFT_CATEGORY_VIDEO_DECODER));
        return attributes_->SetGUID(MFT_TRANSFORM_CLSID_Attribute, CLSID_CMSH264DecoderMFT);
    }

    HRESULT STDMETHODCALLTYPE GetStreamLimits(DWORD* min_in, DWORD* max_in, DWORD* min_out, DWORD* max_out) override {
        if (!min_in || !max_in || !min_out || !max_out) return E_POINTER;
        *min_in = *max_in = *min_out = *max_out = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamCount(DWORD* inputs, DWORD* outputs) override {
        if (!inputs || !outputs) return E_POINTER;
        *inputs = *outputs = 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetStreamIDs(DWORD inputs, DWORD* in, DWORD outputs, DWORD* out) override {
        if (!inputs || !outputs) return MF_E_BUFFERTOOSMALL;
        if (!in || !out) return E_POINTER;
        *in = *out = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetInputStreamInfo(DWORD id, MFT_INPUT_STREAM_INFO* info) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        *info = {};
        info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER | MFT_INPUT_STREAM_DOES_NOT_ADDREF;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamInfo(DWORD id, MFT_OUTPUT_STREAM_INFO* info) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (!info) return E_POINTER;
        std::lock_guard lock(mutex_);
        *info = {};
        info->dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER |
                        MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE | MFT_OUTPUT_STREAM_PROVIDES_SAMPLES;
        info->cbSize = size_.bytes();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAttributes(IMFAttributes** out) override {
        return out ? attributes_.CopyTo(out) : E_POINTER;
    }
    HRESULT STDMETHODCALLTYPE GetInputStreamAttributes(DWORD id, IMFAttributes** out) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        return out ? input_attributes_.CopyTo(out) : E_POINTER;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStreamAttributes(DWORD id, IMFAttributes** out) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        return out ? output_attributes_.CopyTo(out) : E_POINTER;
    }
    HRESULT STDMETHODCALLTYPE DeleteInputStream(DWORD) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE AddInputStreams(DWORD, DWORD*) override { return E_NOTIMPL; }

    HRESULT STDMETHODCALLTYPE GetInputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (index > 1) return MF_E_NO_MORE_TYPES;
        ComPtr<IMFMediaType> type;
        CHECK_HR(MFCreateMediaType(&type));
        CHECK_HR(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        CHECK_HR(type->SetGUID(MF_MT_SUBTYPE, index ? MFVideoFormat_H264_ES : MFVideoFormat_H264));
        CHECK_HR(type->SetUINT32(MF_MT_COMPRESSED, TRUE));
        *out = type.Detach();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputAvailableType(DWORD id, DWORD index, IMFMediaType** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        std::lock_guard lock(mutex_);
        if (!input_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (index) return MF_E_NO_MORE_TYPES;
        return nv12_type(input_.Get(), size_, out);
    }

    HRESULT STDMETHODCALLTYPE SetInputType(DWORD id, IMFMediaType* type, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (flags & ~MFT_SET_TYPE_TEST_ONLY) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        Size size;
        unsigned length = 0;
        std::vector<uint8_t> config;
        ComPtr<IMFMediaType> input;
        if (type) {
            GUID subtype;
            if (!video_type(type, subtype) || (subtype != MFVideoFormat_H264 && subtype != MFVideoFormat_H264_ES))
                return MF_E_INVALIDMEDIATYPE;
            // H.264 clients may supply nothing except the subtype. A provisional
            // output type is renegotiated when the first picture arrives.
            if (FAILED(MFGetAttributeSize(type, MF_MT_FRAME_SIZE, &size.width, &size.height)) || (!size.width && !size.height))
                size = {1920, 1080};
            if (!size.bytes()) return MF_E_INVALIDMEDIATYPE;
            CHECK_HR(sequence_header(type, config, length));
            sps_size(config.data(), config.size(), size.width, size.height);
            if (!size.bytes()) return MF_E_INVALIDMEDIATYPE;
        }
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        if (frame_.bytes || !times_.empty() || drain_ != DrainState::Idle)
            return MF_E_TRANSFORM_CANNOT_CHANGE_MEDIATYPE_WHILE_PROCESSING;
        if (type) CHECK_HR(copy_type(type, &input));
        ComPtr<IMFMediaType> output;
        if (type && output_ && size == size_) CHECK_HR(nv12_type(input.Get(), size, &output));
        close();
        output_ = std::move(output);
        input_ = std::move(input);
        size_ = size;
        config_ = std::move(config);
        length_ = length;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetOutputType(DWORD id, IMFMediaType* type, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (flags & ~MFT_SET_TYPE_TEST_ONLY) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        if (!type) {
            if (!flags) output_.Reset();
            return S_OK;
        }
        if (!input_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        GUID subtype;
        const UINT64 dims = PackSize(size_.width, size_.height);
        if (!video_type(type, subtype) || subtype != MFVideoFormat_NV12 ||
            MFGetAttributeUINT64(type, MF_MT_FRAME_SIZE, dims) != dims ||
            MFGetAttributeUINT32(type, MF_MT_DEFAULT_STRIDE, size_.width) != size_.width ||
            MFGetAttributeUINT32(type, MF_MT_SAMPLE_SIZE, size_.bytes()) != size_.bytes() ||
            MFGetAttributeUINT32(type, MF_MT_COMPRESSED, FALSE))
            return MF_E_INVALIDMEDIATYPE;
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        ComPtr<IMFMediaType> output;
        CHECK_HR(nv12_type(input_.Get(), size_, &output));
        CHECK_HR(type->CopyAllItems(output.Get()));
        output_ = std::move(output);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetInputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        std::lock_guard lock(mutex_);
        return copy_type(input_.Get(), out);
    }
    HRESULT STDMETHODCALLTYPE GetOutputCurrentType(DWORD id, IMFMediaType** out) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        std::lock_guard lock(mutex_);
        return copy_type(output_.Get(), out);
    }
    HRESULT STDMETHODCALLTYPE GetInputStatus(DWORD id, DWORD* flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (!flags) return E_POINTER;
        std::lock_guard lock(mutex_);
        if (blocked_ && output_) CHECK_HR(poll());
        *flags = input_ && output_ && accepting() ? MFT_INPUT_STATUS_ACCEPT_DATA : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetOutputStatus(DWORD* flags) override {
        if (!flags) return E_POINTER;
        std::lock_guard lock(mutex_);
        *flags = 0;
        if (input_ && output_) {
            CHECK_HR(poll());
            if (frame_.bytes) *flags = MFT_OUTPUT_STATUS_SAMPLE_READY;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetOutputBounds(LONGLONG, LONGLONG) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE ProcessEvent(DWORD id, IMFMediaEvent* event) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        return event ? E_NOTIMPL : E_POINTER;
    }

    HRESULT STDMETHODCALLTYPE ProcessMessage(MFT_MESSAGE_TYPE message, ULONG_PTR param) override {
        std::lock_guard lock(mutex_);
        switch (message) {
            case MFT_MESSAGE_COMMAND_DRAIN:
                if (!session_ || drain_ != DrainState::Idle) return S_OK;
                drain_ = DrainState::Pending;
                return queue_eos();
            case MFT_MESSAGE_COMMAND_FLUSH:
            case MFT_MESSAGE_COMMAND_FLUSH_OUTPUT_STREAM:
                return flush();
            case MFT_MESSAGE_NOTIFY_END_STREAMING:
                close();
                return S_OK;
            case MFT_MESSAGE_SET_D3D_MANAGER:
                return param ? E_NOTIMPL : S_OK;
            default:
                // START_OF_STREAM needs no allocation. END_OF_STREAM precedes DRAIN.
                return S_OK;
        }
    }

    HRESULT STDMETHODCALLTYPE ProcessInput(DWORD id, IMFSample* sample, DWORD flags) override {
        if (id) return MF_E_INVALIDSTREAMNUMBER;
        if (!sample) return E_POINTER;
        if (flags) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        if (!input_ || !output_) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (!accepting()) return MF_E_NOTACCEPTING;

        ComPtr<IMFMediaBuffer> buffer;
        CHECK_HR(sample->ConvertToContiguousBuffer(&buffer));
        BYTE* data;
        DWORD n;
        CHECK_HR(buffer->Lock(&data, nullptr, &n));
        bool valid = annex_b(data, n, packet_, length_);
        CHECK_HR(buffer->Unlock());
        if (!valid || packet_.empty() || packet_.size() > kCapacity) return MF_E_INVALID_STREAM_DATA;

        Time time{};
        if (FAILED(sample->GetSampleTime(&time.pts))) time.pts = next_time_;
        if (FAILED(sample->GetSampleDuration(&time.duration)) || time.duration <= 0) time.duration = frame_duration();
        time.discontinuity = MFGetAttributeUINT32(sample, MFSampleExtension_Discontinuity, FALSE);
        const unsigned slice = first_slice(packet_);
        bool sync = slice == 5 || MFGetAttributeUINT32(sample, MFSampleExtension_CleanPoint, FALSE) != 0;
        CHECK_HR(open());
        Request r{.op = Input, .id = session_, .bytes = uint32_t(packet_.size()), .flags = sync ? 1u : 0u,
                  .pts = time.pts / 10, .data = uintptr_t(packet_.data())};
        if (!send(r)) return MF_E_INVALID_STREAM_DATA;
        if (r.result == Again) {
            blocked_ = true;
            return MF_E_NOTACCEPTING;
        }
        if (r.result != Ok) return E_FAIL;
        if (!slice) return S_OK;
        // Bound the history for corrupt pictures that produce no output.
        if (times_.size() == 128) times_.pop_front();
        times_.push_back(time);
        if (time.pts <= INT64_MAX - time.duration) next_time_ = time.pts + time.duration;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ProcessOutput(DWORD flags, DWORD count, MFT_OUTPUT_DATA_BUFFER* out, DWORD* status) override {
        if (!out || !status) return E_POINTER;
        *status = 0;
        if (count != 1 || (flags & ~MFT_PROCESS_OUTPUT_DISCARD_WHEN_NO_BUFFER)) return E_INVALIDARG;
        if (out->dwStreamID) return MF_E_INVALIDSTREAMNUMBER;
        out->pEvents = nullptr;
        out->dwStatus = 0;
        std::lock_guard lock(mutex_);
        if (!input_ || !output_) return MF_E_TRANSFORM_TYPE_NOT_SET;

        if (format_change_) {
            format_change_ = false;
            output_.Reset();
            out->dwStatus = MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
            return MF_E_TRANSFORM_STREAM_CHANGE;
        }
        // A synchronous caller takes NEED_MORE_INPUT as the end of drain. Give
        // MediaCodec time to return delayed pictures and then its explicit End.
        const DWORD started = GetTickCount();
        for (;;) {
            CHECK_HR(poll());
            if (frame_.bytes) break;
            if (drain_ == DrainState::Idle) return MF_E_TRANSFORM_NEED_MORE_INPUT;
            if (GetTickCount() - started >= 2000) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            Sleep(1);
        }
        const Size decoded{frame_.width, frame_.height};
        if (size_ != decoded) {
            size_ = decoded;
            output_.Reset();
            out->dwStatus = MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
            return MF_E_TRANSFORM_STREAM_CHANGE;
        }
        HRESULT hr = deliver(*out);
        return hr;
    }

private:
    struct Time {
        LONGLONG pts, duration;
        UINT32 discontinuity;
    };
    enum class DrainState { Idle, Pending, Sent };

    std::mutex mutex_;
    ComPtr<IMFAttributes> attributes_, input_attributes_, output_attributes_;
    ComPtr<IMFMediaType> input_, output_;
    Size size_;
    unsigned length_ = 0;
    std::vector<uint8_t> config_, packet_;
    uint32_t session_ = 0;
    DrainState drain_ = DrainState::Idle;
    bool blocked_ = false;
    bool format_change_ = false;
    std::deque<Time> times_;
    LONGLONG next_time_ = 0;
    Request frame_;
    ComPtr<PictureBuffer> pixels_;

    bool accepting() const { return !blocked_ && !frame_.bytes && drain_ == DrainState::Idle; }

    LONGLONG frame_duration() const {
        UINT32 num, den;
        if (SUCCEEDED(MFGetAttributeRatio(input_.Get(), MF_MT_FRAME_RATE, &num, &den)) && num && den)
            return (10000000LL * den + num / 2) / num;
        return 0;
    }

    bool send(Request& r) {
        bool ok = call(r);
        if (ok) return true;
        // A codec error retires its ID on the other side of the bridge.
        session_ = 0;
        reset();
        return false;
    }

    HRESULT open() {
        if (session_) return S_OK;
        Size actual = size_;
        sps_size(packet_.data(), packet_.size(), actual.width, actual.height);
        if (!actual.bytes()) return MF_E_INVALIDMEDIATYPE;
        Request r{.op = Open, .width = actual.width, .height = actual.height,
                  .bytes = uint32_t(config_.size()), .data = uintptr_t(config_.data())};
        if (!send(r) || r.result != Ok || !r.id) return MF_E_HW_MFT_FAILED_START_STREAMING;
        session_ = r.id;
        format_change_ = size_ != actual;
        size_ = actual;
        return S_OK;
    }

    void reset() {
        format_change_ = false;
        drain_ = DrainState::Idle;
        blocked_ = false;
        frame_ = {};
        times_.clear();
        next_time_ = 0;
    }

    HRESULT flush() {
        reset();
        if (!session_) return S_OK;
        Request r{.op = Flush, .id = session_};
        return send(r) && r.result == Ok ? S_OK : E_FAIL;
    }

    void close() {
        if (session_) {
            Request r{.op = Close, .id = session_};
            send(r);
            session_ = 0;
        }
        reset();
        pixels_.Reset();
    }

    HRESULT queue_eos() {
        Request r{.op = Drain, .id = session_};
        if (!send(r)) return E_FAIL;
        if (r.result == Ok) drain_ = DrainState::Sent;
        else if (r.result != Again) return E_FAIL;
        return S_OK;
    }

    // Keep one picture across status queries, type renegotiation and short buffers.
    HRESULT poll() {
        if (frame_.bytes || !session_) return S_OK;
        // Reuse on Again and for caller-provided buffers. A flush can discard
        // a trimmed picture after a failed AddBuffer.
        if (!pixels_ || pixels_.Get()->capacity != kCapacity) {
            pixels_.Reset();
            pixels_.Attach(new (std::nothrow) PictureBuffer);
            if (!pixels_ || !pixels_.Get()->data) {
                pixels_.Reset();
                return E_OUTOFMEMORY;
            }
        }
        Request r{.op = Output, .id = session_, .bytes = kCapacity, .data = uintptr_t(pixels_.Get()->data)};
        if (!send(r)) return E_FAIL;
        blocked_ = false;
        if (r.result == Again) {
            if (drain_ == DrainState::Pending) return queue_eos();
            return S_OK;
        }
        if (r.result == End && drain_ == DrainState::Sent) {
            // Keep in-band parameter sets for a new segment on the same stream.
            return flush();
        }
        if (r.result != Ok || !r.bytes || r.bytes != Size{r.width, r.height}.bytes()) return MF_E_INVALID_STREAM_DATA;
        frame_ = r;
        return S_OK;
    }

    HRESULT deliver(MFT_OUTPUT_DATA_BUFFER& out) {
        ComPtr<IMFSample> created;
        IMFSample* sample = out.pSample;
        if (!sample) {
            CHECK_HR(MFCreateSample(&created));
            sample = created.Get();
        }
        DWORD count;
        CHECK_HR(sample->GetBufferCount(&count));
        if (count > 1) return E_INVALIDARG;  // One contiguous NV12 buffer per picture.

        // Match by codec PTS, not submission order. B pictures can be reordered,
        // and a round trip in microseconds would discard the low 100 ns digit.
        auto it = std::find_if(times_.begin(), times_.end(), [this](const Time& t) { return t.pts / 10 == frame_.pts; });
        if (frame_.pts < INT64_MIN / 10 || frame_.pts > INT64_MAX / 10) return MF_E_INVALID_TIMESTAMP;
        Time time = it != times_.end() ? *it : Time{frame_.pts * 10, frame_duration(), 0};

        PictureBuffer* picture = pixels_.Get();
        const bool direct = !count && picture->trim(frame_.bytes);
        ComPtr<IMFMediaBuffer> buffer;
        if (!direct) {
            if (count) CHECK_HR(sample->GetBufferByIndex(0, &buffer));
            else CHECK_HR(MFCreateMemoryBuffer(frame_.bytes, &buffer));
            BYTE* dst;
            DWORD capacity;
            CHECK_HR(buffer->Lock(&dst, &capacity, nullptr));
            if (capacity >= frame_.bytes) std::memcpy(dst, picture->data, frame_.bytes);
            CHECK_HR(buffer->Unlock());
            if (capacity < frame_.bytes) return MF_E_BUFFERTOOSMALL;
            CHECK_HR(buffer->SetCurrentLength(frame_.bytes));
        }
        CHECK_HR(sample->SetSampleTime(time.pts));
        CHECK_HR(sample->SetSampleDuration(time.duration));
        CHECK_HR(sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE));
        CHECK_HR(sample->SetUINT32(MFSampleExtension_Discontinuity, time.discontinuity));
        // Publish last so a failed delivery leaves the picture private for retry.
        if (!count) {
            CHECK_HR(sample->AddBuffer(direct ? picture : buffer.Get()));
            if (direct) pixels_.Reset();
        }
        if (created) out.pSample = created.Detach();
        if (it != times_.end()) times_.erase(it);
        frame_ = {};
        return S_OK;
    }
};

#include "aac.hpp"

struct Factory final : Object<Factory, IClassFactory> {
    bool audio;
    explicit Factory(bool aac) : audio(aac) {}
    template<class T>
    static HRESULT create(REFIID iid, void** out) {
        auto* decoder = new (std::nothrow) T;
        if (!decoder) return E_OUTOFMEMORY;
        HRESULT hr = decoder->initialize();
        if (SUCCEEDED(hr)) hr = decoder->QueryInterface(iid, out);
        decoder->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        return audio ? create<AudioDecoder>(iid, out) : create<Decoder>(iid, out);
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        lock ? ++objects : --objects;
        return S_OK;
    }
};
}  // namespace

extern "C" HRESULT WINAPI PntGetClassObject(REFCLSID clsid, REFIID iid, void** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (clsid != CLSID_CMSH264DecoderMFT && clsid != CLSID_CMSAACDecMFT) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) Factory(clsid == CLSID_CMSAACDecMFT);
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(iid, out);
    factory->Release();
    return hr;
}

extern "C" HRESULT WINAPI PntCanUnloadNow() { return objects ? S_FALSE : S_OK; }
}  // namespace pntvideo
