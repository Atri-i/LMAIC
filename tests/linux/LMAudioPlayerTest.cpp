// LMAIC framework
#include <LMAIC/LMAudio.h>

#include <pulse/pulseaudio.h>

#include <condition_variable>
#include <iostream>
#include <mutex>
#include <string_view>
#include <vector>

struct pa_threaded_mainloop {
    std::recursive_mutex mutex;
    std::condition_variable_any changed;
};

struct pa_context {
    pa_context_notify_cb_t changed = nullptr;
    void* user = nullptr;
};

struct pa_operation {
    pa_stream_success_cb_t done = nullptr;
    void* user = nullptr;
    int references = 1;
    bool cancelled = false;
};

struct pa_stream {
    pa_context* context = nullptr;
    pa_stream_notify_cb_t changed = nullptr;
    void* user = nullptr;
    pa_buffer_attr attributes{};
    size_t written = 0;
};

namespace {

using std::chrono::milliseconds;

int gFailures = 0;
int gOperations = 0;
pa_threaded_mainloop* gLoop = nullptr;
pa_context* gContext = nullptr;
pa_stream* gStream = nullptr;
pa_context_state_t gContextState = PA_CONTEXT_CONNECTING;
pa_stream_state_t gStreamState = PA_STREAM_CREATING;
std::vector<pa_operation*> gDrains;

void expect(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++gFailures;
    }
}

pa_operation* newOperation(pa_stream_success_cb_t done, void* user) {
    ++gOperations;
    return new pa_operation{done, user};
}

void serverAccepts() {
    std::lock_guard lock(gLoop->mutex);
    gContextState = PA_CONTEXT_READY;
    gContext->changed(gContext, gContext->user);
    gStreamState = PA_STREAM_READY;
    gStream->changed(gStream, gStream->user);
}

void answerDrain(size_t index) {
    std::lock_guard lock(gLoop->mutex);
    auto* drain = gDrains[index];
    if (!drain->cancelled) drain->done(gStream, 1, drain->user);
    ::pa_operation_unref(drain);
}

void reset() {
    gContextState = PA_CONTEXT_CONNECTING;
    gStreamState = PA_STREAM_CREATING;
    gDrains.clear();
}

LMAudioClip clip() { return LMAudioClip::tone(440, milliseconds(10)); }

void lateAnswerDoesNotEndTheNextClip() {
    LMAudioPlayer player;
    player.play(clip());
    serverAccepts();
    expect(gStream->attributes.prebuf == 2, "a clip of one frame starts to play");
    player.play(clip());
    expect(gDrains.size() == 2 && gStream->written == 2 * clip().samples.size() * 2, "both clips are sent");
    answerDrain(0);
    expect(player.playing(), "the answer for the first clip does not end the second one");
    answerDrain(1);
    expect(!player.playing(), "the second clip ends");
    player.waitIdle();
    player.play(clip());
    player.stop();
    answerDrain(2);
    expect(!player.playing(), "stopped");
}

void queuedClipIsWaitedFor() {
    LMAudioPlayer player;
    player.play(clip());
    serverAccepts();
    player.enqueue(clip());
    answerDrain(0);
    expect(player.playing() && gDrains.size() == 2, "a clip added at the end is waited for");
    answerDrain(1);
    expect(!player.playing() && gStream->written == 2 * clip().samples.size() * 2, "the queue ends");
}

void playerDiesWhileDraining() {
    {
        LMAudioPlayer player;
        player.play(clip());
        serverAccepts();
    }
    expect(gDrains.size() == 1 && gDrains[0]->cancelled, "nobody calls a player that is gone");
    ::pa_operation_unref(gDrains[0]);
}

}

extern "C" {

pa_threaded_mainloop* pa_threaded_mainloop_new() { return gLoop = new pa_threaded_mainloop; }
void pa_threaded_mainloop_free(pa_threaded_mainloop* loop) { delete loop; }
int pa_threaded_mainloop_start(pa_threaded_mainloop*) { return 0; }
void pa_threaded_mainloop_stop(pa_threaded_mainloop*) {}
void pa_threaded_mainloop_lock(pa_threaded_mainloop* loop) { loop->mutex.lock(); }
void pa_threaded_mainloop_unlock(pa_threaded_mainloop* loop) { loop->mutex.unlock(); }
void pa_threaded_mainloop_wait(pa_threaded_mainloop* loop) { loop->changed.wait(loop->mutex); }
void pa_threaded_mainloop_signal(pa_threaded_mainloop* loop, int) { loop->changed.notify_all(); }
void pa_threaded_mainloop_set_name(pa_threaded_mainloop*, const char*) {}
pa_mainloop_api* pa_threaded_mainloop_get_api(pa_threaded_mainloop*) { return nullptr; }

pa_context* pa_context_new(pa_mainloop_api*, const char*) { return gContext = new pa_context; }
void pa_context_set_state_callback(pa_context* context, pa_context_notify_cb_t changed, void* user) {
    context->changed = changed;
    context->user = user;
}
int pa_context_connect(pa_context*, const char*, pa_context_flags_t, const pa_spawn_api*) { return 0; }
pa_context_state_t pa_context_get_state(const pa_context*) { return gContextState; }
int pa_context_errno(const pa_context*) { return 0; }
void pa_context_disconnect(pa_context*) {}
void pa_context_unref(pa_context* context) { delete context; }

pa_stream* pa_stream_new(pa_context* context, const char*, const pa_sample_spec*, const pa_channel_map*) {
    return gStream = new pa_stream{.context = context};
}
void pa_stream_set_state_callback(pa_stream* stream, pa_stream_notify_cb_t changed, void* user) {
    stream->changed = changed;
    stream->user = user;
}
void pa_stream_set_write_callback(pa_stream*, pa_stream_request_cb_t, void*) {}
void pa_stream_set_underflow_callback(pa_stream*, pa_stream_notify_cb_t, void*) {}
int pa_stream_connect_playback(pa_stream* stream, const char*, const pa_buffer_attr* attributes, pa_stream_flags_t,
                               const pa_cvolume*, pa_stream*) {
    stream->attributes = *attributes;
    return 0;
}
int pa_stream_write(pa_stream* stream, const void*, size_t bytes, pa_free_cb_t, int64_t, pa_seek_mode_t) {
    stream->written += bytes;
    return 0;
}
size_t pa_stream_writable_size(const pa_stream* stream) { return stream->attributes.tlength; }
pa_operation* pa_stream_flush(pa_stream*, pa_stream_success_cb_t, void*) { return newOperation(nullptr, nullptr); }
pa_operation* pa_stream_drain(pa_stream*, pa_stream_success_cb_t done, void* user) {
    auto* operation = newOperation(done, user);
    ++operation->references;
    gDrains.push_back(operation);
    return operation;
}
pa_stream_state_t pa_stream_get_state(const pa_stream*) { return gStreamState; }
pa_context* pa_stream_get_context(const pa_stream* stream) { return stream->context; }
int pa_stream_disconnect(pa_stream*) { return 0; }
void pa_stream_unref(pa_stream* stream) { delete stream; }

void pa_operation_cancel(pa_operation* operation) { operation->cancelled = true; }
void pa_operation_unref(pa_operation* operation) {
    if (--operation->references > 0) return;
    --gOperations;
    delete operation;
}

}

int main() {
    for (auto* test : {lateAnswerDoesNotEndTheNextClip, queuedClipIsWaitedFor, playerDiesWhileDraining}) {
        test();
        expect(gOperations == 0, "every operation is released");
        reset();
    }
    if (gFailures == 0) std::cout << "LMAudioPlayer: all tests passed\n";
    return gFailures == 0 ? 0 : 1;
}
// LMAIC framework
