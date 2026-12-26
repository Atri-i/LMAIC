// LMAIC framework
#include "LMAIC/LMAudio.h"

#include "LMAIC/LMLogger.h"

#include <pulse/pulseaudio.h>
#include <pulse/simple.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace {

constexpr std::string_view kTag = "LMAudio";
thread_local const void* tCapturing = nullptr;

pa_sample_spec specOf(const LMAudioClip& clip) noexcept {
    pa_sample_spec spec{};
    spec.format = PA_SAMPLE_S16LE;
    spec.rate = clip.sampleRate;
    spec.channels = clip.channels;
    return spec;
}

void dropPartialFrame(LMAudioClip& clip) {
    if (clip.channels > 1) {
        clip.samples.resize(clip.samples.size() - clip.samples.size() % clip.channels);
    }
}

uint32_t bytesFor(const pa_sample_spec& spec, std::chrono::milliseconds length) noexcept {
    const auto frames = std::max<uint64_t>(1, static_cast<uint64_t>(spec.rate) * static_cast<uint64_t>(length.count()) / 1000);
    return static_cast<uint32_t>(frames * spec.channels * sizeof(int16_t));
}

}

namespace lmaic::audio {

bool serverAvailable(std::chrono::milliseconds timeout) {
    pa_mainloop* loop = pa_mainloop_new();
    if (!loop) {
        return false;
    }
    pa_context* context = pa_context_new(pa_mainloop_get_api(loop), "LMAIC probe");
    bool ready = false;
    if (context && pa_context_connect(context, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) >= 0) {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (true) {
            const auto state = pa_context_get_state(context);
            if (state == PA_CONTEXT_READY) {
                ready = true;
                break;
            }
            if (!PA_CONTEXT_IS_GOOD(state)) {
                break;
            }
            const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0) {
                break;
            }
            if (pa_mainloop_prepare(loop, static_cast<int>(left.count())) < 0 || pa_mainloop_poll(loop) < 0 ||
                pa_mainloop_dispatch(loop) < 0) {
                break;
            }
        }
        pa_context_disconnect(context);
    }
    if (context) {
        pa_context_unref(context);
    }
    pa_mainloop_free(loop);
    return ready;
}

}

struct LMAudioCapture::Impl {
    using Callback = std::function<void(std::span<const int16_t>)>;
    struct Closer {
        void operator()(pa_simple* stream) const noexcept { pa_simple_free(stream); }
    };
    using Stream = std::unique_ptr<pa_simple, Closer>;

    Options mOptions;
    std::atomic_bool mRunning{false};
    std::thread mThread{};
    std::mutex mMutex{};
    std::condition_variable mWake{};
    Stream mStream{};
    Callback mNext{};
    bool mEnding = false;

    [[nodiscard]] bool onCaptureThread() const noexcept { return tCapturing == this; }

    [[nodiscard]] size_t chunkSamples() const noexcept {
        const auto frames = std::max<uint64_t>(1, static_cast<uint64_t>(mOptions.sampleRate) *
                                                      static_cast<uint64_t>(mOptions.chunk.count()) / 1000);
        return static_cast<size_t>(frames) * mOptions.channels;
    }

    Stream open(int& error) const {
        pa_sample_spec spec{};
        spec.format = PA_SAMPLE_S16LE;
        spec.rate = mOptions.sampleRate;
        spec.channels = mOptions.channels;
        pa_buffer_attr attr{};
        attr.maxlength = static_cast<uint32_t>(-1);
        attr.tlength = static_cast<uint32_t>(-1);
        attr.prebuf = static_cast<uint32_t>(-1);
        attr.minreq = static_cast<uint32_t>(-1);
        const size_t frameBytes = static_cast<size_t>(mOptions.channels) * sizeof(int16_t);
        attr.fragsize = static_cast<uint32_t>(std::max(frameBytes, chunkSamples() / 2 / mOptions.channels * frameBytes));
        return Stream(pa_simple_new(nullptr, mOptions.appName.c_str(), PA_STREAM_RECORD,
                                    mOptions.device.empty() ? nullptr : mOptions.device.c_str(), "capture", &spec,
                                    nullptr, &attr, &error));
    }

    void openOrThrow() {
        int error = 0;
        mStream = open(error);
        if (!mStream) {
            throw LMAudioError(std::string("cannot open capture: ") + pa_strerror(error));
        }
    }

    bool sleepFor(std::chrono::milliseconds delay) {
        std::unique_lock lock(mMutex);
        return !mWake.wait_for(lock, delay, [this] { return !mRunning.load(); });
    }

    void restart(Callback onChunk) {
        {
            std::lock_guard lock(mMutex);
            if (mEnding) {
                return;
            }
        }
        mStream.reset();
        openOrThrow();
        mNext = std::move(onChunk);
        std::lock_guard lock(mMutex);
        mRunning.store(!mEnding);
    }

    void launch(const std::shared_ptr<Impl>& self, Callback onChunk) {
        openOrThrow();
        mNext = std::move(onChunk);
        Callback unused;
        std::lock_guard lock(mMutex);
        mEnding = false;
        mRunning.store(true);
        try {
            mThread = std::thread([self] { self->loop(); });
        } catch (...) {
            mRunning.store(false);
            mStream.reset();
            mNext.swap(unused);
            throw;
        }
    }

    void loop() {
        tCapturing = this;
        Callback onChunk;
        std::vector<int16_t> buffer(chunkSamples());
        auto delay = std::chrono::milliseconds(500);
        bool outageLogged = false;
        while (true) {
            while (mNext) {
                std::exchange(mNext, nullptr).swap(onChunk);
            }
            if (!mRunning.load()) {
                if (!onChunk) {
                    break;
                }
                Callback().swap(onChunk);
                continue;
            }
            if (!mStream) {
                if (!sleepFor(delay)) {
                    continue;
                }
                int error = 0;
                mStream = open(error);
                if (!mStream) {
                    if (!outageLogged) {
                        LMLogger::warn(kTag) << "capture reconnect failed: " << pa_strerror(error);
                        outageLogged = true;
                    }
                    delay = std::min(delay * 2, std::chrono::milliseconds(5000));
                    continue;
                }
                LMLogger::info(kTag) << "capture reconnected";
                outageLogged = false;
                delay = std::chrono::milliseconds(500);
            }
            int error = 0;
            if (pa_simple_read(mStream.get(), buffer.data(), buffer.size() * sizeof(int16_t), &error) < 0) {
                LMLogger::warn(kTag) << "capture read failed: " << pa_strerror(error);
                mStream.reset();
                continue;
            }
            if (!mRunning.load()) {
                continue;
            }
            try {
                onChunk(std::span<const int16_t>(buffer));
            } catch (const std::exception& e) {
                LMLogger::err(kTag) << "capture callback threw: " << e;
            } catch (...) {
                LMLogger::err(kTag) << "capture callback threw";
            }
        }
        mStream.reset();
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
    mImpl->mWake.notify_all();
    if (!inside && mImpl->mThread.joinable()) {
        mImpl->mThread.join();
    }
}

bool LMAudioCapture::running() const noexcept {
    return mImpl->mRunning.load();
}

struct LMAudioPlayer::Impl {
    Options mOptions;
    pa_threaded_mainloop* mLoop = nullptr;
    pa_context* mContext = nullptr;
    pa_stream* mStream = nullptr;
    pa_sample_spec mStreamSpec{};
    bool mStreamReady = false;
    std::optional<LMAudioClip> mCurrent{};
    size_t mPosition = 0;
    std::deque<LMAudioClip> mQueue{};
    std::atomic_bool mPlaying{false};
    uint64_t mGeneration = 0;
    uint64_t mDrainGeneration = 0;
    bool mResync = true;
    bool mDrainPending = false;
    bool mWroteSinceDrain = false;
    bool mOutageWarned = false;

    struct Lock {
        pa_threaded_mainloop* mLoop;
        explicit Lock(pa_threaded_mainloop* loop) : mLoop(loop) { pa_threaded_mainloop_lock(mLoop); }
        ~Lock() { pa_threaded_mainloop_unlock(mLoop); }
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;
    };

    [[nodiscard]] uint32_t targetBytes() const noexcept { return bytesFor(mStreamSpec, mOptions.bufferLength); }

    void setIdle() {
        mPlaying.store(false);
        pa_threaded_mainloop_signal(mLoop, 0);
    }

    void dropAll() {
        ++mGeneration;
        mDrainPending = false;
        mCurrent.reset();
        mPosition = 0;
        mQueue.clear();
        setIdle();
    }

    void warn(std::string_view what, int error) {
        if (!mOutageWarned) {
            LMLogger::warn(kTag) << what << ": " << pa_strerror(error);
            mOutageWarned = true;
        }
    }

    void retireStream() {
        if (!mStream) {
            return;
        }
        pa_stream_set_state_callback(mStream, nullptr, nullptr);
        pa_stream_set_write_callback(mStream, nullptr, nullptr);
        pa_stream_set_underflow_callback(mStream, nullptr, nullptr);
        pa_stream_disconnect(mStream);
        pa_stream_unref(mStream);
        mStream = nullptr;
        mStreamReady = false;
        mDrainPending = false;
    }

    void retireContext() {
        retireStream();
        if (!mContext) {
            return;
        }
        pa_context_set_state_callback(mContext, nullptr, nullptr);
        pa_context_disconnect(mContext);
        pa_context_unref(mContext);
        mContext = nullptr;
    }

    bool ensureContext() {
        if (mContext && !PA_CONTEXT_IS_GOOD(pa_context_get_state(mContext))) {
            retireContext();
        }
        if (mContext) {
            return true;
        }
        mContext = pa_context_new(pa_threaded_mainloop_get_api(mLoop), mOptions.appName.c_str());
        if (!mContext) {
            warn("cannot create audio context", PA_ERR_INTERNAL);
            return false;
        }
        pa_context_set_state_callback(mContext, &Impl::onContextState, this);
        if (pa_context_connect(mContext, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0) {
            warn("cannot connect to audio server", pa_context_errno(mContext));
            retireContext();
            return false;
        }
        return true;
    }

    [[nodiscard]] const LMAudioClip* nextClip() const noexcept {
        if (mCurrent && mPosition < mCurrent->samples.size()) {
            return &*mCurrent;
        }
        return mQueue.empty() ? nullptr : &mQueue.front();
    }

    [[nodiscard]] bool sameSpec(const LMAudioClip& clip) const noexcept {
        return mStream && mStreamSpec.rate == clip.sampleRate && mStreamSpec.channels == clip.channels;
    }

    void openStreamIfNeeded() {
        if (!mContext || pa_context_get_state(mContext) != PA_CONTEXT_READY) {
            return;
        }
        const LMAudioClip* clip = nextClip();
        if (!clip) {
            return;
        }
        if (sameSpec(*clip)) {
            if (mStreamReady) {
                feed(std::max<size_t>(writableBytes(), targetBytes()));
            }
            return;
        }
        retireStream();
        mStreamSpec = specOf(*clip);
        if (!pa_sample_spec_valid(&mStreamSpec)) {
            LMLogger::warn(kTag) << "unsupported clip format: " << clip->sampleRate << " Hz, "
                                 << static_cast<int>(clip->channels) << " ch";
            dropAll();
            return;
        }
        mStream = pa_stream_new(mContext, "playback", &mStreamSpec, nullptr);
        if (!mStream) {
            warn("cannot create playback stream", pa_context_errno(mContext));
            dropAll();
            return;
        }
        pa_stream_set_state_callback(mStream, &Impl::onStreamState, this);
        pa_stream_set_write_callback(mStream, &Impl::onWrite, this);
        pa_stream_set_underflow_callback(mStream, &Impl::onUnderflow, this);
        pa_buffer_attr attr{};
        attr.maxlength = static_cast<uint32_t>(-1);
        attr.tlength = targetBytes();
        // One frame starts at once like 0, but with 0 PulseAudio plays silence after the end and may not report it for 30 seconds.
        attr.prebuf = static_cast<uint32_t>(pa_frame_size(&mStreamSpec));
        attr.minreq = std::max<uint32_t>(bytesFor(mStreamSpec, std::chrono::milliseconds(10)), 4);
        attr.fragsize = static_cast<uint32_t>(-1);
        const auto flags = static_cast<pa_stream_flags_t>(PA_STREAM_ADJUST_LATENCY | PA_STREAM_INTERPOLATE_TIMING |
                                                          PA_STREAM_AUTO_TIMING_UPDATE);
        if (pa_stream_connect_playback(mStream, mOptions.device.empty() ? nullptr : mOptions.device.c_str(), &attr,
                                       flags, nullptr, nullptr) < 0) {
            warn("cannot connect playback stream", pa_context_errno(mContext));
            retireStream();
            dropAll();
            return;
        }
        mResync = true;
    }

    [[nodiscard]] size_t writableBytes() const noexcept {
        if (!mStreamReady) {
            return 0;
        }
        const size_t bytes = pa_stream_writable_size(mStream);
        return bytes == static_cast<size_t>(-1) ? 0 : bytes;
    }

    [[nodiscard]] bool exhausted() const noexcept {
        const LMAudioClip* clip = nextClip();
        return !clip || !sameSpec(*clip);
    }

    void requestDrain() {
        mDrainPending = true;
        mWroteSinceDrain = false;
        mDrainGeneration = mGeneration;
        pa_operation* op = pa_stream_drain(mStream, &Impl::onDrained, this);
        if (op) {
            pa_operation_unref(op);
        } else {
            mDrainPending = false;
        }
    }

    void feed(size_t bytes) {
        if (!mStreamReady) {
            return;
        }
        const size_t frameSamples = mStreamSpec.channels;
        size_t budget = bytes / sizeof(int16_t);
        while (budget >= frameSamples) {
            if (!mCurrent || mPosition >= mCurrent->samples.size()) {
                if (mQueue.empty()) {
                    break;
                }
                mCurrent = std::move(mQueue.front());
                mQueue.pop_front();
                mPosition = 0;
            }
            if (!sameSpec(*mCurrent)) {
                break;
            }
            const size_t left = mCurrent->samples.size() - mPosition;
            const size_t count = std::min(left, budget - budget % frameSamples);
            if (count == 0) {
                break;
            }
            if (pa_stream_write(mStream, mCurrent->samples.data() + mPosition, count * sizeof(int16_t), nullptr, 0,
                                mResync ? PA_SEEK_RELATIVE_ON_READ : PA_SEEK_RELATIVE) < 0) {
                warn("playback write failed", pa_context_errno(mContext));
                dropAll();
                return;
            }
            mResync = false;
            mWroteSinceDrain = true;
            mPosition += count;
            budget -= count;
        }
        if (exhausted() && !mDrainPending && mPlaying.load()) {
            requestDrain();
        }
    }

    void start(LMAudioClip clip) {
        ++mGeneration;
        mDrainPending = false;
        mQueue.clear();
        mCurrent = std::move(clip);
        mPosition = 0;
        mPlaying.store(true);
        if (!ensureContext()) {
            dropAll();
            return;
        }
        if (mStreamReady && sameSpec(*mCurrent)) {
            if (pa_operation* op = pa_stream_flush(mStream, nullptr, nullptr)) {
                pa_operation_unref(op);
            }
            mResync = true;
            feed(std::max<size_t>(writableBytes(), targetBytes()));
            return;
        }
        openStreamIfNeeded();
    }

    static void onContextState(pa_context* context, void* userdata) {
        auto& self = *static_cast<Impl*>(userdata);
        const auto state = pa_context_get_state(context);
        if (state == PA_CONTEXT_READY) {
            if (self.mOutageWarned) {
                LMLogger::info(kTag) << "audio server reachable again";
            }
            self.mOutageWarned = false;
            self.openStreamIfNeeded();
        } else if (!PA_CONTEXT_IS_GOOD(state)) {
            self.warn("audio server connection lost", pa_context_errno(context));
            self.retireStream();
            self.dropAll();
        }
    }

    static void onStreamState(pa_stream* stream, void* userdata) {
        auto& self = *static_cast<Impl*>(userdata);
        const auto state = pa_stream_get_state(stream);
        if (state == PA_STREAM_READY) {
            self.mStreamReady = true;
            self.mResync = true;
            self.feed(std::max<size_t>(self.writableBytes(), self.targetBytes()));
        } else if (!PA_STREAM_IS_GOOD(state)) {
            self.warn("playback stream failed", pa_context_errno(pa_stream_get_context(stream)));
            self.retireStream();
            self.dropAll();
        }
    }

    static void onWrite(pa_stream*, size_t bytes, void* userdata) {
        static_cast<Impl*>(userdata)->feed(bytes);
    }

    static void onUnderflow(pa_stream*, void* userdata) {
        static_cast<Impl*>(userdata)->mResync = true;
    }

    static void onDrained(pa_stream*, int, void* userdata) {
        auto& self = *static_cast<Impl*>(userdata);
        if (self.mDrainGeneration != self.mGeneration || !self.mDrainPending) {
            return;
        }
        self.mDrainPending = false;
        if (!self.exhausted()) {
            return;
        }
        if (self.mWroteSinceDrain) {
            self.requestDrain();
            return;
        }
        if (self.nextClip()) {
            self.openStreamIfNeeded();
            return;
        }
        self.mCurrent.reset();
        self.mPosition = 0;
        self.mResync = true;
        self.setIdle();
    }
};

LMAudioPlayer::LMAudioPlayer() : LMAudioPlayer(Options{}) {}

LMAudioPlayer::LMAudioPlayer(Options options) : mImpl(std::make_unique<Impl>()) {
    mImpl->mOptions = std::move(options);
    if (mImpl->mOptions.bufferLength.count() <= 0) {
        mImpl->mOptions.bufferLength = std::chrono::milliseconds(40);
    }
    mImpl->mLoop = pa_threaded_mainloop_new();
    if (!mImpl->mLoop) {
        throw LMAudioError("pa_threaded_mainloop_new failed");
    }
    pa_threaded_mainloop_set_name(mImpl->mLoop, "LMAudioPlayer");
    if (pa_threaded_mainloop_start(mImpl->mLoop) < 0) {
        pa_threaded_mainloop_free(mImpl->mLoop);
        throw LMAudioError("pa_threaded_mainloop_start failed");
    }
    Impl::Lock lock(mImpl->mLoop);
    mImpl->ensureContext();
}

LMAudioPlayer::~LMAudioPlayer() {
    {
        Impl::Lock lock(mImpl->mLoop);
        mImpl->retireContext();
        mImpl->mPlaying.store(false);
    }
    pa_threaded_mainloop_stop(mImpl->mLoop);
    pa_threaded_mainloop_free(mImpl->mLoop);
}

void LMAudioPlayer::play(LMAudioClip clip) {
    dropPartialFrame(clip);
    Impl::Lock lock(mImpl->mLoop);
    if (clip.empty()) {
        if (mImpl->mStreamReady) {
            if (pa_operation* op = pa_stream_flush(mImpl->mStream, nullptr, nullptr)) {
                pa_operation_unref(op);
            }
            mImpl->mResync = true;
        }
        mImpl->dropAll();
        return;
    }
    mImpl->start(std::move(clip));
}

void LMAudioPlayer::enqueue(LMAudioClip clip) {
    dropPartialFrame(clip);
    if (clip.empty()) {
        return;
    }
    Impl::Lock lock(mImpl->mLoop);
    if (!mImpl->mPlaying.load()) {
        mImpl->start(std::move(clip));
        return;
    }
    mImpl->mQueue.push_back(std::move(clip));
    if (mImpl->mStreamReady) {
        mImpl->feed(mImpl->writableBytes());
    }
}

void LMAudioPlayer::stop() {
    play(LMAudioClip{});
}

bool LMAudioPlayer::playing() const noexcept {
    return mImpl->mPlaying.load();
}

void LMAudioPlayer::waitIdle() {
    Impl::Lock lock(mImpl->mLoop);
    while (mImpl->mPlaying.load()) {
        pa_threaded_mainloop_wait(mImpl->mLoop);
    }
}

std::optional<std::chrono::microseconds> LMAudioPlayer::latency() const {
    Impl::Lock lock(mImpl->mLoop);
    if (!mImpl->mStreamReady) {
        return std::nullopt;
    }
    pa_usec_t usec = 0;
    int negative = 0;
    if (pa_stream_get_latency(mImpl->mStream, &usec, &negative) < 0) {
        return std::nullopt;
    }
    return std::chrono::microseconds(negative ? 0 : static_cast<int64_t>(usec));
}
// LMAIC framework
