// LMAIC framework
#include "LMAIC/LMAudio.h"

#include "LMAIC/LMLogger.h"
#include "LMWindows.h"

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <propsys.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif

namespace {

using lmaic::windows::Handle;

constexpr std::string_view kTag = "LMAudio";
thread_local const void* tCapturing = nullptr;
constexpr PROPERTYKEY kFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
constexpr DWORD kStreamFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

template <typename T>
class Com final {
public:
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }

    T* operator->() const noexcept { return mPointer; }
    [[nodiscard]] T* get() const noexcept { return mPointer; }
    explicit operator bool() const noexcept { return mPointer != nullptr; }
    [[nodiscard]] T** out() noexcept {
        reset();
        return &mPointer;
    }
    [[nodiscard]] void** outVoid() noexcept { return reinterpret_cast<void**>(out()); }
    void reset() noexcept {
        if (mPointer) mPointer->Release();
        mPointer = nullptr;
    }

private:
    T* mPointer = nullptr;
};

class ComScope final {
public:
    ComScope() noexcept : mReady(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    ~ComScope() {
        if (mReady) ::CoUninitialize();
    }

private:
    bool mReady = false;
};

std::string describe(HRESULT code) {
    if (code == AUDCLNT_E_DEVICE_INVALIDATED) return "audio device removed";
    if (code == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return "no audio device";
    if (code == E_ACCESSDENIED) return "access denied (check microphone privacy settings)";
    return lmaic::windows::errorText(static_cast<DWORD>(code));
}

struct CoText {
    PWSTR value = nullptr;
    CoText() = default;
    CoText(const CoText&) = delete;
    CoText& operator=(const CoText&) = delete;
    ~CoText() { ::CoTaskMemFree(value); }
};

std::string friendlyName(IMMDevice* device) {
    Com<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, properties.out()))) return {};
    PROPVARIANT value{};
    std::string name;
    if (SUCCEEDED(properties->GetValue(kFriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal) {
        name = lmaic::windows::narrow(value.pwszVal);
    }
    ::PropVariantClear(&value);
    return name;
}

HRESULT findDevice(EDataFlow flow, const std::string& wanted, Com<IMMDevice>& device) {
    Com<IMMDeviceEnumerator> enumerator;
    HRESULT code = ::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), enumerator.outVoid());
    if (FAILED(code)) return code;
    if (wanted.empty()) return enumerator->GetDefaultAudioEndpoint(flow, eConsole, device.out());
    if (SUCCEEDED(enumerator->GetDevice(lmaic::windows::widen(wanted).c_str(), device.out()))) return S_OK;
    Com<IMMDeviceCollection> devices;
    UINT count = 0;
    if (FAILED(code = enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, devices.out())) || FAILED(code = devices->GetCount(&count))) return code;
    for (UINT index = 0; index < count; ++index) {
        if (SUCCEEDED(devices->Item(index, device.out())) && friendlyName(device.get()) == wanted) return S_OK;
    }
    device.reset();
    return HRESULT_FROM_WIN32(ERROR_NOT_FOUND);
}

struct Stream {
    Com<IAudioClient> client{};
    Handle ready{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::wstring deviceId{};
    uint32_t rate = 0;
    uint8_t channels = 0;
    UINT32 frames = 0;

    HRESULT open(EDataFlow flow, const std::string& wanted, uint32_t sampleRate, uint8_t channelCount, std::chrono::milliseconds length) {
        close();
        Com<IMMDevice> device;
        HRESULT code = findDevice(flow, wanted, device);
        if (FAILED(code)) return code;
        CoText id;
        if (SUCCEEDED(device->GetId(&id.value)) && id.value) deviceId = id.value;
        if (FAILED(code = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.outVoid()))) return code;
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = channelCount;
        format.nSamplesPerSec = sampleRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = static_cast<WORD>(channelCount * sizeof(int16_t));
        format.nAvgBytesPerSec = sampleRate * format.nBlockAlign;
        if (FAILED(code = client->Initialize(AUDCLNT_SHAREMODE_SHARED, kStreamFlags, length.count() * 10000, 0, &format, nullptr)) ||
            FAILED(code = client->SetEventHandle(ready.get())) || FAILED(code = client->GetBufferSize(&frames))) {
            client.reset();
            return code;
        }
        rate = sampleRate;
        channels = channelCount;
        return S_OK;
    }

    void close() noexcept {
        if (client) client->Stop();
        client.reset();
        deviceId.clear();
        rate = 0;
        channels = 0;
    }
};

}

namespace lmaic::audio {

bool serverAvailable(std::chrono::milliseconds) {
    const ComScope com;
    Com<IMMDevice> device;
    return SUCCEEDED(findDevice(eRender, {}, device));
}

}

struct LMAudioCapture::Impl {
    using Callback = std::function<void(std::span<const int16_t>)>;

    Options mOptions;
    std::atomic_bool mRunning{false};
    std::thread mThread{};
    std::mutex mMutex{};
    Handle mStop{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    Stream mStream{};
    Com<IAudioCaptureClient> mCapture{};
    Callback mNext{};
    bool mEnding = false;

    [[nodiscard]] bool onCaptureThread() const noexcept { return tCapturing == this; }

    [[nodiscard]] size_t chunkSamples() const noexcept {
        const auto frames = std::max<uint64_t>(1, static_cast<uint64_t>(mOptions.sampleRate) * static_cast<uint64_t>(mOptions.chunk.count()) / 1000);
        return static_cast<size_t>(frames) * mOptions.channels;
    }

    void close() noexcept {
        mCapture.reset();
        mStream.close();
    }

    HRESULT open() {
        close();
        HRESULT code = mStream.open(eCapture, mOptions.device, mOptions.sampleRate, mOptions.channels, std::max(mOptions.chunk * 2, std::chrono::milliseconds(100)));
        if (SUCCEEDED(code)) code = mStream.client->GetService(__uuidof(IAudioCaptureClient), mCapture.outVoid());
        if (SUCCEEDED(code)) code = mStream.client->Start();
        if (FAILED(code)) close();
        return code;
    }

    void deliver(const Callback& onChunk, std::vector<int16_t>& pending) const {
        const size_t size = chunkSamples();
        size_t offset = 0;
        for (; pending.size() - offset >= size && mRunning.load() && !mNext; offset += size) {
            try {
                onChunk(std::span<const int16_t>(pending).subspan(offset, size));
            } catch (const std::exception& e) {
                LMLogger::err(kTag) << "capture callback threw: " << e;
            } catch (...) {
                LMLogger::err(kTag) << "capture callback threw";
            }
        }
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(offset));
    }

    HRESULT readPackets(std::vector<int16_t>& pending) const {
        while (true) {
            UINT32 frames = 0;
            HRESULT code = mCapture->GetNextPacketSize(&frames);
            if (FAILED(code) || frames == 0) return code;
            BYTE* data = nullptr;
            DWORD flags = 0;
            if (FAILED(code = mCapture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) return code;
            const size_t samples = static_cast<size_t>(frames) * mOptions.channels;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                pending.insert(pending.end(), samples, 0);
            } else {
                const auto* source = reinterpret_cast<const int16_t*>(data);
                pending.insert(pending.end(), source, source + samples);
            }
            if (FAILED(code = mCapture->ReleaseBuffer(frames))) return code;
        }
    }

    void restart(Callback onChunk) {
        {
            std::lock_guard lock(mMutex);
            if (mEnding) return;
        }
        if (const HRESULT code = open(); FAILED(code)) throw LMAudioError("cannot open capture: " + describe(code));
        mNext = std::move(onChunk);
        std::lock_guard lock(mMutex);
        mRunning.store(!mEnding);
    }

    void launch(const std::shared_ptr<Impl>& self, Callback onChunk) {
        ::ResetEvent(mStop.get());
        mNext = std::move(onChunk);
        std::promise<HRESULT> opened;
        auto result = opened.get_future();
        {
            std::lock_guard lock(mMutex);
            mEnding = false;
            mThread = std::thread([self, promise = std::move(opened)]() mutable { self->loop(std::move(promise)); });
        }
        if (const HRESULT code = result.get(); FAILED(code)) {
            mThread.join();
            mNext = nullptr;
            throw LMAudioError("cannot open capture: " + describe(code));
        }
    }

    void loop(std::promise<HRESULT> opened) {
        const ComScope com;
        const HRESULT first = open();
        if (SUCCEEDED(first)) mRunning.store(true);
        opened.set_value(first);
        if (FAILED(first)) return;

        tCapturing = this;
        Callback onChunk;
        std::vector<int16_t> pending;
        auto delay = std::chrono::milliseconds(500);
        bool outageLogged = false;
        while (true) {
            while (mNext) {
                pending.clear();
                std::exchange(mNext, nullptr).swap(onChunk);
            }
            if (!mRunning.load()) {
                if (!onChunk) break;
                Callback().swap(onChunk);
                continue;
            }
            if (!mStream.client) {
                if (::WaitForSingleObject(mStop.get(), static_cast<DWORD>(delay.count())) == WAIT_OBJECT_0) continue;
                if (const HRESULT code = open(); FAILED(code)) {
                    if (!outageLogged) LMLogger::warn(kTag) << "capture reconnect failed: " << describe(code);
                    outageLogged = true;
                    delay = std::min(delay * 2, std::chrono::milliseconds(5000));
                    continue;
                }
                LMLogger::info(kTag) << "capture reconnected";
                outageLogged = false;
                delay = std::chrono::milliseconds(500);
            }
            const HANDLE handles[] = {mStop.get(), mStream.ready.get()};
            if (::WaitForMultipleObjects(2, handles, FALSE, 200) == WAIT_OBJECT_0) continue;
            if (const HRESULT code = readPackets(pending); FAILED(code)) {
                LMLogger::warn(kTag) << "capture read failed: " << describe(code);
                close();
                continue;
            }
            deliver(onChunk, pending);
        }
        close();
    }
};

LMAudioCapture::LMAudioCapture() : LMAudioCapture(Options{}) {}

LMAudioCapture::LMAudioCapture(Options options) : mImpl(std::make_shared<Impl>()) {
    mImpl->mOptions = std::move(options);
}

LMAudioCapture::~LMAudioCapture() {
    stop();
    if (mImpl->onCaptureThread()) {
        std::lock_guard lock(mImpl->mMutex);
        mImpl->mThread.detach();
    }
}

void LMAudioCapture::start(std::function<void(std::span<const int16_t>)> onChunk) {
    stop();
    const auto impl = mImpl;
    const auto& options = impl->mOptions;
    if (options.sampleRate == 0 || options.channels == 0 || options.chunk.count() <= 0) {
        throw LMAudioError("invalid capture options");
    }
    if (!onChunk) {
        throw LMAudioError("capture callback is empty");
    }
    if (impl->onCaptureThread()) {
        impl->restart(std::move(onChunk));
    } else {
        impl->launch(impl, std::move(onChunk));
    }
}

void LMAudioCapture::stop() {
    const bool inside = mImpl->onCaptureThread();
    {
        std::lock_guard lock(mImpl->mMutex);
        mImpl->mRunning.store(false);
        mImpl->mEnding = mImpl->mEnding || !inside;
    }
    if (inside) return;
    ::SetEvent(mImpl->mStop.get());
    if (mImpl->mThread.joinable()) {
        mImpl->mThread.join();
    }
}

bool LMAudioCapture::running() const noexcept {
    return mImpl->mRunning.load();
}

struct LMAudioPlayer::Impl {
    Options mOptions;
    mutable std::mutex mMutex{};
    std::condition_variable mIdle{};
    Handle mWake{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    std::thread mThread{};
    std::optional<LMAudioClip> mCurrent{};
    size_t mPosition = 0;
    std::deque<LMAudioClip> mQueue{};
    std::atomic_bool mPlaying{false};
    std::atomic<int64_t> mLatency{-1};
    bool mFlush = false;
    bool mQuit = false;

    Stream mStream{};
    Com<IAudioRenderClient> mRender{};
    bool mStarted = false;
    bool mOutageWarned = false;

    void wake() const noexcept { ::SetEvent(mWake.get()); }

    void dropAllLocked() {
        mCurrent.reset();
        mPosition = 0;
        mQueue.clear();
        mPlaying.store(false);
        mIdle.notify_all();
    }

    void pause(DWORD ms) const noexcept {
        const HANDLE handles[] = {mWake.get(), mStream.ready.get()};
        ::WaitForMultipleObjects(mStarted ? 2 : 1, handles, FALSE, ms);
    }

    void closeStream() {
        mRender.reset();
        mStream.close();
        mStarted = false;
        mLatency.store(-1);
    }

    void failed(std::string_view what, HRESULT code) {
        if (!mOutageWarned) LMLogger::warn(kTag) << what << ": " << describe(code);
        mOutageWarned = true;
        closeStream();
        std::lock_guard lock(mMutex);
        dropAllLocked();
    }

    void haltStream() {
        if (mStream.client && mStarted) {
            mStream.client->Stop();
            mStream.client->Reset();
        }
        mStarted = false;
    }

    [[nodiscard]] bool defaultDeviceChanged() const {
        if (!mOptions.device.empty() || !mStream.client) return false;
        Com<IMMDevice> device;
        CoText id;
        return SUCCEEDED(findDevice(eRender, {}, device)) && SUCCEEDED(device->GetId(&id.value)) && id.value && mStream.deviceId != id.value;
    }

    bool openStream(uint32_t rate, uint8_t channels) {
        closeStream();
        HRESULT code = mStream.open(eRender, mOptions.device, rate, channels, mOptions.bufferLength);
        if (SUCCEEDED(code)) code = mStream.client->GetService(__uuidof(IAudioRenderClient), mRender.outVoid());
        if (FAILED(code)) {
            failed("cannot open playback", code);
            return false;
        }
        mOutageWarned = false;
        return true;
    }

    bool nextLocked() {
        while (!mCurrent || mPosition >= mCurrent->samples.size() / mCurrent->channels * mCurrent->channels) {
            mCurrent.reset();
            mPosition = 0;
            if (mQueue.empty()) return false;
            mCurrent = std::move(mQueue.front());
            mQueue.pop_front();
        }
        return true;
    }

    void settle() {
        if (mStarted) {
            UINT32 padding = 0;
            if (const HRESULT code = mStream.client->GetCurrentPadding(&padding); FAILED(code)) return failed("playback failed", code);
            if (padding > 0) return pause(5);
            if (::WaitForSingleObject(mWake.get(), 10) == WAIT_OBJECT_0) return wake();
            haltStream();
        }
        {
            std::lock_guard lock(mMutex);
            if (mCurrent || !mQueue.empty() || mFlush || mQuit) return;
            mPlaying.store(false);
            mIdle.notify_all();
        }
        ::WaitForSingleObject(mWake.get(), INFINITE);
    }

    void feed() {
        UINT32 padding = 0;
        HRESULT code = mStream.client->GetCurrentPadding(&padding);
        if (FAILED(code)) return failed("playback failed", code);
        const UINT32 room = mStream.frames - std::min(padding, mStream.frames);
        if (room == 0) return pause(100);
        {
            std::lock_guard lock(mMutex);
            if (mFlush || !mCurrent) return;
            const size_t channels = mCurrent->channels;
            const auto count = static_cast<UINT32>(std::min<size_t>(room, (mCurrent->samples.size() - mPosition) / channels));
            BYTE* target = nullptr;
            if (SUCCEEDED(code = mRender->GetBuffer(count, &target))) {
                std::memcpy(target, mCurrent->samples.data() + mPosition, count * channels * sizeof(int16_t));
                code = mRender->ReleaseBuffer(count, 0);
                mPosition += count * channels;
                padding += count;
            }
        }
        if (SUCCEEDED(code) && !mStarted) {
            code = mStream.client->Start();
            mStarted = SUCCEEDED(code);
        }
        if (FAILED(code)) return failed("playback write failed", code);
        REFERENCE_TIME device = 0;
        mStream.client->GetStreamLatency(&device);
        mLatency.store(static_cast<int64_t>(padding) * 1000000 / mStream.rate + device / 10);
    }

    void loop() {
        const ComScope com;
        while (true) {
            uint32_t rate = 0;
            uint8_t channels = 0;
            bool flush = false;
            {
                std::lock_guard lock(mMutex);
                if (mQuit) break;
                flush = std::exchange(mFlush, false);
                if (nextLocked()) {
                    rate = mCurrent->sampleRate;
                    channels = mCurrent->channels;
                }
            }
            if (flush) haltStream();
            if (rate == 0) {
                settle();
                continue;
            }
            const bool matches = mStream.client && mStream.rate == rate && mStream.channels == channels;
            if (matches && (mStarted || !defaultDeviceChanged())) {
                feed();
                continue;
            }
            if (mStarted) {
                UINT32 padding = 0;
                if (SUCCEEDED(mStream.client->GetCurrentPadding(&padding)) && padding > 0) {
                    pause(5);
                    continue;
                }
            }
            openStream(rate, channels);
        }
        closeStream();
    }

    void replace(LMAudioClip clip) {
        {
            std::lock_guard lock(mMutex);
            mQueue.clear();
            mPosition = 0;
            mFlush = true;
            if (clip.empty()) {
                dropAllLocked();
            } else {
                mCurrent = std::move(clip);
                mPlaying.store(true);
            }
        }
        wake();
    }
};

LMAudioPlayer::LMAudioPlayer() : LMAudioPlayer(Options{}) {}

LMAudioPlayer::LMAudioPlayer(Options options) : mImpl(std::make_unique<Impl>()) {
    mImpl->mOptions = std::move(options);
    if (mImpl->mOptions.bufferLength.count() <= 0) {
        mImpl->mOptions.bufferLength = std::chrono::milliseconds(40);
    }
    mImpl->mThread = std::thread([impl = mImpl.get()] { impl->loop(); });
}

LMAudioPlayer::~LMAudioPlayer() {
    {
        std::lock_guard lock(mImpl->mMutex);
        mImpl->mQuit = true;
        mImpl->dropAllLocked();
    }
    mImpl->wake();
    mImpl->mThread.join();
}

void LMAudioPlayer::play(LMAudioClip clip) {
    mImpl->replace(std::move(clip));
}

void LMAudioPlayer::enqueue(LMAudioClip clip) {
    if (clip.empty()) {
        return;
    }
    {
        std::lock_guard lock(mImpl->mMutex);
        mImpl->mQueue.push_back(std::move(clip));
        mImpl->mPlaying.store(true);
    }
    mImpl->wake();
}

void LMAudioPlayer::stop() {
    play(LMAudioClip{});
}

bool LMAudioPlayer::playing() const noexcept {
    return mImpl->mPlaying.load();
}

void LMAudioPlayer::waitIdle() {
    std::unique_lock lock(mImpl->mMutex);
    mImpl->mIdle.wait(lock, [this] { return !mImpl->mPlaying.load(); });
}

std::optional<std::chrono::microseconds> LMAudioPlayer::latency() const {
    const auto value = mImpl->mLatency.load();
    return value < 0 ? std::nullopt : std::optional(std::chrono::microseconds(value));
}
// LMAIC framework
