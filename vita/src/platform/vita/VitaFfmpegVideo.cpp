#include "platform/vita/VitaFfmpegVideo.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <psp2/kernel/threadmgr.h>
#include <vitaGL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>

namespace odv {

namespace {
constexpr int kBuffers = 5;          // decoded frames: queued ahead, shown, and two the GPU may still read
constexpr double kAheadMs = 250;     // decode this far past the clock
constexpr int kMaxWidth = 960, kMaxHeight = 544;  // larger videos are scaled down to the screen
} // namespace

struct FfmpegVideo::Impl {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* codec = nullptr;
    SwsContext* sws = nullptr;
    AVFrame* decoded = nullptr;
    AVPacket* packet = nullptr;
    int stream = -1;
    double timeBase = 0;  // seconds per pts unit
    int width = 0, height = 0;  // output size (multiples of 16)

    // Buffers: 0 free, 1 ready (pts set), 2 shown or retired (owned by the main thread).
    struct Buffer {
        void* raw = nullptr;
        uint8_t* data = nullptr;  // NV12, 256-aligned, GPU-mapped
        int state = 0;
        double ptsMs = 0;
    } buffers[kBuffers];
    Mutex m;

    SceUID thread = -1;
    std::atomic<bool> quit{false};
    std::atomic<double> targetMs{0};
    std::atomic<bool> seekRequested{false};
    std::atomic<double> seekToMs{0};
    std::atomic<bool> ended{false};
    std::atomic<double> lastDecodedMs{-1e9};  // written by the decoder, read by the main thread

    static int entry(unsigned int, void* argp) {
        (*static_cast<Impl**>(argp))->run();
        return 0;
    }

    int freeBuffer() {
        std::lock_guard<Mutex> lock(m);
        for (int i = 0; i < kBuffers; ++i)
            if (buffers[i].state == 0) return i;
        return -1;
    }

    void dropReady() {
        std::lock_guard<Mutex> lock(m);
        for (auto& b : buffers)
            if (b.state == 1) b.state = 0;
    }

    void doSeek(double ms) {
        const int64_t ts = static_cast<int64_t>(std::max(0.0, ms) / 1000.0 / timeBase);
        av_seek_frame(fmt, stream, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codec);
        dropReady();
        lastDecodedMs = -1e9;
        ended = false;
    }

    // Converts the decoded frame into a free buffer (false when none is free).
    bool store(double ptsMs) {
        const int i = freeBuffer();
        if (i < 0) return false;
        Buffer& b = buffers[i];
        uint8_t* dst[4] = {b.data, b.data + static_cast<size_t>(width) * height, nullptr, nullptr};
        int stride[4] = {width, width, 0, 0};
        sws_scale(sws, decoded->data, decoded->linesize, 0, decoded->height, dst, stride);
        std::lock_guard<Mutex> lock(m);
        b.ptsMs = ptsMs;
        b.state = 1;
        return true;
    }

    void run() {
        while (!quit.load()) {
            if (seekRequested.exchange(false)) doSeek(seekToMs.load());
            const double target = targetMs.load();
            // Far enough ahead, or no room: wait for the clock.
            if (ended.load() || lastDecodedMs.load() > target + kAheadMs || freeBuffer() < 0) {
                sceKernelDelayThread(4000);
                continue;
            }
            const int r = av_read_frame(fmt, packet);
            if (r < 0) {
                ended = true;
                continue;
            }
            if (packet->stream_index != stream) {
                av_packet_unref(packet);
                continue;
            }
            if (avcodec_send_packet(codec, packet) < 0) {
                av_packet_unref(packet);
                continue;
            }
            av_packet_unref(packet);
            while (!quit.load() && avcodec_receive_frame(codec, decoded) == 0) {
                const int64_t pts = decoded->best_effort_timestamp != AV_NOPTS_VALUE ? decoded->best_effort_timestamp : decoded->pts;
                const double ptsMs = pts != AV_NOPTS_VALUE ? pts * timeBase * 1000.0 : lastDecodedMs.load() + 33;
                lastDecodedMs = ptsMs;
                // Behind the clock: not converted (catching up costs only the decode).
                if (ptsMs < targetMs.load() - 40) continue;
                while (!quit.load() && !store(ptsMs)) {
                    if (seekRequested.load()) break;
                    sceKernelDelayThread(4000);
                }
            }
        }
    }

    void release() {
        if (thread >= 0) {
            quit = true;
            sceKernelWaitThreadEnd(thread, nullptr, nullptr);
            sceKernelDeleteThread(thread);
            thread = -1;
        }
        if (sws) sws_freeContext(sws);
        if (decoded) av_frame_free(&decoded);
        if (packet) av_packet_free(&packet);
        if (codec) avcodec_free_context(&codec);
        if (fmt) avformat_close_input(&fmt);
        for (auto& b : buffers)
            if (b.raw) vglFree(b.raw);
        sws = nullptr;
    }
};

FfmpegVideo::~FfmpegVideo() { close(); }

bool FfmpegVideo::supported(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == "avi" || ext == "mkv" || ext == "wmv" || ext == "asf" || ext == "ogv" || ext == "divx" || ext == "xvid";
}

bool FfmpegVideo::open(const std::string& path) {
    close();
    auto* I = new Impl;
    auto fail = [&]() {
        I->release();
        delete I;
        return false;
    };
    if (avformat_open_input(&I->fmt, path.c_str(), nullptr, nullptr) < 0) return fail();
    if (avformat_find_stream_info(I->fmt, nullptr) < 0) return fail();
    const AVCodec* dec = nullptr;
    I->stream = av_find_best_stream(I->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
    if (I->stream < 0 || !dec) return fail();
    AVStream* st = I->fmt->streams[I->stream];
    I->codec = avcodec_alloc_context3(dec);
    if (!I->codec || avcodec_parameters_to_context(I->codec, st->codecpar) < 0) return fail();
    I->codec->thread_count = 1;  // decoded on our own thread
    if (avcodec_open2(I->codec, dec, nullptr) < 0) return fail();
    I->timeBase = av_q2d(st->time_base);
    const int srcW = I->codec->width, srcH = I->codec->height;
    if (srcW <= 0 || srcH <= 0) return fail();
    const double scale = std::min(1.0, std::min(static_cast<double>(kMaxWidth) / srcW, static_cast<double>(kMaxHeight) / srcH));
    I->width = std::max(16, static_cast<int>(srcW * scale) / 16 * 16);
    I->height = std::max(16, static_cast<int>(srcH * scale) / 16 * 16);
    I->sws = sws_getContext(srcW, srcH, I->codec->pix_fmt, I->width, I->height, AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, nullptr, nullptr,
                            nullptr);
    I->decoded = av_frame_alloc();
    I->packet = av_packet_alloc();
    if (!I->sws || !I->decoded || !I->packet) return fail();
    const size_t bytes = static_cast<size_t>(I->width) * I->height * 3 / 2;
    for (auto& b : I->buffers) {
        b.raw = vglAlloc(bytes + 256, VGL_MEM_RAM);
        if (!b.raw) return fail();
        b.data = reinterpret_cast<uint8_t*>((reinterpret_cast<uintptr_t>(b.raw) + 255) / 256 * 256);
    }
    I->thread = sceKernelCreateThread("odv_video", reinterpret_cast<SceKernelThreadEntry>(&Impl::entry), 0x10000100 + 15, 0x40000,
                                      0, 0x20000 /* core 1 */, nullptr);
    if (I->thread < 0) return fail();
    Impl* self = I;
    sceKernelStartThread(I->thread, sizeof(self), &self);
    impl_ = I;
    opened_ = true;
    return true;
}

void FfmpegVideo::close() {
    if (texture_) {
        GLuint t = texture_;
        glBindTexture(GL_TEXTURE_2D, t);
        if (ownData_) vglOverloadTexDataPointer(GL_TEXTURE_2D, ownData_);
        glDeleteTextures(1, &t);
        texture_ = 0;
        ownData_ = nullptr;
    }
    if (impl_) {
        impl_->release();
        delete impl_;
        impl_ = nullptr;
    }
    opened_ = false;
    shown_ = -1;
    retired_[0] = retired_[1] = -1;
}

void FfmpegVideo::update(double videoTimeMs, bool running) {
    if (!impl_) return;
    Impl& I = *impl_;
    if (videoTimeMs < 0) return;  // before the video's start time
    (void)running;  // paused: the clock stands still, so the target does
    const double previous = I.targetMs.load();
    I.targetMs = videoTimeMs;
    // A jump (a seek, a retry, the skip button): the decoder starts over from there. (Forward jumps count
    // once decoding has started; before that the decoder is already heading for the clock.)
    const double decodedTo = I.lastDecodedMs.load();
    if (videoTimeMs < previous - 200 || (decodedTo > -1e8 && videoTimeMs > decodedTo + 2000)) {
        I.seekToMs = videoTimeMs;
        I.seekRequested = true;
    }

    // The newest ready frame that is due; earlier ready frames are dropped.
    int pick = -1;
    {
        std::lock_guard<Mutex> lock(I.m);
        double best = -1e18;
        for (int i = 0; i < kBuffers; ++i)
            if (I.buffers[i].state == 1 && I.buffers[i].ptsMs <= videoTimeMs + 8 && I.buffers[i].ptsMs > best) {
                best = I.buffers[i].ptsMs;
                pick = i;
            }
        if (pick >= 0) {
            for (int i = 0; i < kBuffers; ++i)
                if (I.buffers[i].state == 1 && I.buffers[i].ptsMs < best) I.buffers[i].state = 0;
            I.buffers[pick].state = 2;
            // The previously shown buffer is retired; the one retired two frames ago is free again.
            if (retired_[1] >= 0) I.buffers[retired_[1]].state = 0;
            retired_[1] = retired_[0];
            retired_[0] = shown_;
        }
    }
    if (pick < 0) return;
    if (!texture_) {
        GLuint t = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, VGL_YUV420P_NV12_BT601, I.width, I.height, 0, VGL_YUV420P_NV12_BT601, GL_UNSIGNED_BYTE, nullptr);
        ownData_ = vglGetTexDataPointer(GL_TEXTURE_2D);
        texture_ = t;
    }
    glBindTexture(GL_TEXTURE_2D, texture_);
    vglOverloadTexDataPointer(GL_TEXTURE_2D, I.buffers[pick].data);
    shown_ = pick;
}

gfx::TextureRegion FfmpegVideo::frame() const {
    gfx::TextureRegion r;
    if (!impl_ || !texture_ || shown_ < 0) return r;
    r.texture = texture_;
    r.width = impl_->width;
    r.height = impl_->height;
    return r;
}

} // namespace odv
