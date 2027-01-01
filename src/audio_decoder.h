#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <cstdint>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace lr {

// Native Windows Media Foundation PCM decoder -> 48 kHz stereo float32!
// Zero external DLLs (supports .mp3, .flac, .m4a, .aac, .wav, .wma on Windows 11).
class MfAudioDecoder {
public:
    static constexpr uint32_t kSampleRate = 48000;
    static constexpr uint32_t kChannels = 2;

    MfAudioDecoder() {}
    ~MfAudioDecoder() { Close(); }

    bool Open(const std::wstring& path) {
        Close();
        HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        didCoInit_ = (coHr == S_OK || coHr == S_FALSE);
        if (!mfStarted_) {
            if (SUCCEEDED(MFStartup(MF_VERSION))) mfStarted_ = true;
            else return false;
        }

        IMFAttributes* attr = nullptr;
        MFCreateAttributes(&attr, 1);
        if (attr) attr->SetUINT32(MF_LOW_LATENCY, FALSE);

        HRESULT hr = MFCreateSourceReaderFromURL(path.c_str(), attr, &reader_);
        if (attr) attr->Release();
        if (FAILED(hr) || !reader_) {
            Close();
            return false;
        }

        reader_->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
        reader_->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

        IMFMediaType* outType = nullptr;
        if (FAILED(MFCreateMediaType(&outType))) { Close(); return false; }
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, kChannels);
        outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kSampleRate);
        outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 32);
        outType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, kChannels * 4);
        outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kSampleRate * kChannels * 4);

        hr = reader_->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, outType);
        outType->Release();
        if (FAILED(hr)) {
            Close();
            return false;
        }

        eof_ = false;
        stash_.clear();
        stashPos_ = 0;
        posFrames_ = 0;
        return true;
    }

    // Reads up to `frameCount` interleaved stereo float32 frames into `dst`.
    // Returns number of frames actually written.
    size_t ReadFrames(float* dst, size_t frameCount) {
        if (!reader_ || !dst || frameCount == 0) return 0;
        size_t wantedFloats = frameCount * kChannels;
        size_t writtenFloats = 0;

        while (writtenFloats < wantedFloats) {
            if (stashPos_ < stash_.size()) {
                size_t avail = stash_.size() - stashPos_;
                size_t take = (avail < (wantedFloats - writtenFloats)) ? avail : (wantedFloats - writtenFloats);
                memcpy(dst + writtenFloats, stash_.data() + stashPos_, take * sizeof(float));
                stashPos_ += take;
                writtenFloats += take;
                continue;
            }
            if (eof_) break;

            DWORD streamIdx = 0, flags = 0;
            LONGLONG ts = 0;
            IMFSample* sample = nullptr;
            HRESULT hr = reader_->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIdx, &flags, &ts, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
                if (sample) sample->Release();
                eof_ = true;
                break;
            }
            if (!sample) continue;

            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                BYTE* raw = nullptr;
                DWORD maxLen = 0, curLen = 0;
                if (SUCCEEDED(buf->Lock(&raw, &maxLen, &curLen)) && raw && curLen >= sizeof(float)) {
                    size_t floatCount = curLen / sizeof(float);
                    stash_.resize(floatCount);
                    memcpy(stash_.data(), raw, floatCount * sizeof(float));
                    stashPos_ = 0;
                    buf->Unlock();
                }
                buf->Release();
            }
            sample->Release();
        }
        posFrames_ += writtenFloats / kChannels;
        return writtenFloats / kChannels;
    }

    uint64_t GetPosMs() const { return (posFrames_ * 1000ULL) / kSampleRate; }

    bool IsEof() const { return eof_ && (stashPos_ >= stash_.size()); }

    uint64_t GetDurationMs() const {
        if (!reader_) return 0;
        PROPVARIANT var; PropVariantInit(&var);
        uint64_t ms = 0;
        if (SUCCEEDED(reader_->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var))) {
            if (var.vt == VT_UI8 && var.uhVal.QuadPart > 0) ms = var.uhVal.QuadPart / 10000ULL;
            else if (var.vt == VT_I8 && var.hVal.QuadPart > 0) ms = static_cast<uint64_t>(var.hVal.QuadPart) / 10000ULL;
            PropVariantClear(&var);
        }
        return ms;
    }

    bool SeekMs(uint64_t ms) {
        if (!reader_) return false;
        PROPVARIANT var; PropVariantInit(&var);
        var.vt = VT_I8;
        var.hVal.QuadPart = static_cast<LONGLONG>(ms) * 10000LL;
        HRESULT hr = reader_->SetCurrentPosition(GUID_NULL, var);
        PropVariantClear(&var);
        stash_.clear();
        stashPos_ = 0;
        eof_ = false;
        if (SUCCEEDED(hr)) {
            posFrames_ = (ms * kSampleRate) / 1000ULL;
            return true;
        }
        return false;
    }

    void Close() {
        if (reader_) { reader_->Release(); reader_ = nullptr; }
        stash_.clear();
        stashPos_ = 0;
        posFrames_ = 0;
        eof_ = true;
        if (mfStarted_) { MFShutdown(); mfStarted_ = false; }
        if (didCoInit_) { CoUninitialize(); didCoInit_ = false; }
    }

private:
    IMFSourceReader* reader_ = nullptr;
    bool mfStarted_ = false;
    bool didCoInit_ = false;
    bool eof_ = true;
    std::vector<float> stash_;
    size_t stashPos_ = 0;
    uint64_t posFrames_ = 0;
};

inline uint64_t ProbeTrackDurationMs(const std::wstring& path) {
    MfAudioDecoder dec;
    uint64_t ms = 0;
    if (dec.Open(path)) {
        ms = dec.GetDurationMs();
        dec.Close();
    }
    return ms > 1000 ? ms : 180000ULL;
}

} // namespace lr
