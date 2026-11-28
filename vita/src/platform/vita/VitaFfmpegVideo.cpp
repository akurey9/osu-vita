#include "platform/vita/VitaFfmpegVideo.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>
}

#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>
#include <vitaGL.h>

#include <malloc.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace odv {

namespace {
constexpr int kBuffers = 5;          // decoded frames: queued ahead, shown, and two the GPU may still read
constexpr double kAheadMs = 250;     // decode this far past the clock
constexpr int kMaxWidth = 960, kMaxHeight = 544;  // software-decoded videos larger than this are scaled down
constexpr int kMaxSoftWidth = 640, kMaxSoftHeight = 368;  // larger ones are decoded at reduced size (lowres)
constexpr int kMaxHwWidth = 1920, kMaxHwHeight = 1088;  // the hardware H.264 decoder's limit
constexpr uint32_t kNoTimestamp = 0xFFFFFFFF;

std::function<void(const std::string&)>& logger() {
    static std::function<void(const std::string&)> f;
    return f;
}
void say(const std::string& text) {
    if (logger()) logger()(text);
}
std::string errText(int code) {
    char buf[96];
    av_strerror(code, buf, sizeof(buf));
    return buf;
}
std::string hex(int v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", static_cast<unsigned>(v));
    return buf;
}
int align16(int v) { return (v + 15) / 16 * 16; }
} // namespace

void setVideoLogger(std::function<void(const std::string&)> log) { logger() = std::move(log); }
void videoLog(const std::string& text) { say(text); }

namespace {
std::atomic<int>& frameMemoryKind() {
    static std::atomic<int> kind{static_cast<int>(VideoMemory::Cdram)};
    return kind;
}
} // namespace

void setVideoFrameMemory(VideoMemory kind) { frameMemoryKind() = static_cast<int>(kind); }
VideoMemory videoFrameMemory() { return static_cast<VideoMemory>(frameMemoryKind().load()); }

bool frameLooksEmpty(const uint8_t* data, size_t bytes) {
    if (!data || bytes == 0) return true;
    constexpr size_t kSamples = 512;
    const size_t step = std::max<size_t>(1, bytes / kSamples);
    for (size_t i = 0; i < bytes; i += step)
        if (data[i] != 0) return false;
    return data[bytes - 1] == 0;
}

namespace {
void* allocFrameBlock(bool cdram, size_t size) {
    const size_t align = cdram ? 0x40000 : 0x100000;
    const size_t aligned = (size + align - 1) & ~(align - 1);
    SceKernelAllocMemBlockOpt opt;
    std::memset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.attr = 0x00000004;  // the alignment below applies
    opt.alignment = static_cast<SceSize>(align);
    const SceUID block = sceKernelAllocMemBlock(
        "odv_video_frame", cdram ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, aligned, &opt);
    if (block < 0) return nullptr;
    void* base = nullptr;
    sceKernelGetMemBlockBase(block, &base);
    if (sceGxmMapMemory(base, aligned, static_cast<SceGxmMemoryAttribFlags>(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE)) < 0) {
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    return base;
}

std::string freeSystemMemory() {
    SceKernelFreeMemorySizeInfo info;
    std::memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (sceKernelGetFreeMemorySize(&info) < 0) return "unknown";
    return "video " + std::to_string(info.size_cdram / 1024) + " KiB, contiguous " + std::to_string(info.size_phycont / 1024) + " KiB";
}
} // namespace

void* allocVideoFrameMemory(size_t size) {
    const bool cdram = videoFrameMemory() == VideoMemory::Cdram;
    void* p = allocFrameBlock(cdram, size);
    if (!p) p = allocFrameBlock(!cdram, size);
    if (!p) say("video: no memory for a " + std::to_string(size / 1024) + " KiB frame (free: " + freeSystemMemory() + ")");
    return p;
}

void* allocCpuFrameMemory(size_t size) {
    const size_t aligned = (size + 0xFFF) & ~static_cast<size_t>(0xFFF);
    const SceUID block = sceKernelAllocMemBlock("odv_video_sw", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, aligned, nullptr);
    if (block < 0) {
        say("video: no RAM for a " + std::to_string(size / 1024) + " KiB frame (free: " + freeSystemMemory() + ")");
        return nullptr;
    }
    void* base = nullptr;
    sceKernelGetMemBlockBase(block, &base);
    if (sceGxmMapMemory(base, aligned, static_cast<SceGxmMemoryAttribFlags>(SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE)) < 0) {
        sceKernelFreeMemBlock(block);
        return nullptr;
    }
    return base;
}

void showVideoFrame(const void* data, unsigned int gxmFormat, int width, int height) {
    SceGxmTexture* tex = vglGetGxmTexture(GL_TEXTURE_2D);
    if (!tex) return;
    sceGxmTextureInitLinear(tex, data, static_cast<SceGxmTextureFormat>(gxmFormat), static_cast<unsigned int>(width),
                            static_cast<unsigned int>(height), 0);
    sceGxmTextureSetMinFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(tex, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(tex, SCE_GXM_TEXTURE_ADDR_CLAMP);
}

bool joinVideoThread(int thread, unsigned int timeoutMs) {
    if (thread < 0) return true;
    SceUInt timeout = timeoutMs * 1000;
    if (sceKernelWaitThreadEnd(thread, nullptr, &timeout) < 0) {
        say("video: a video thread did not stop; it is left running");
        return false;
    }
    sceKernelDeleteThread(thread);
    return true;
}

void freeVideoFrameMemory(void* ptr) {
    if (!ptr) return;
    const SceUID block = sceKernelFindMemBlockByAddr(ptr, 0);
    sceGxmUnmapMemory(ptr);
    if (block >= 0) sceKernelFreeMemBlock(block);
}

struct FfmpegVideo::Impl {
    AVFormatContext* fmt = nullptr;
    AVCodecContext* codec = nullptr;  // software decoding only
    SwsContext* sws = nullptr;
    AVFrame* decoded = nullptr;
    AVPacket* packet = nullptr;
    int stream = -1;
    double timeBase = 0;   // seconds per pts unit
    double startMs = 0;    // the stream's first timestamp (subtracted, so the video starts at 0)
    std::atomic<double> seekBaseMs{0};  // where decoding (re)started: the time of a first frame without timestamp
    bool loggedDecoded = false, loggedReady = false, loggedConvert = false;
    double frameMs = 33.3; // from the stream's frame rate, for frames without a timestamp
    int width = 0, height = 0;    // texture size (multiples of 16)
    int shownW = 0, shownH = 0;   // the picture inside it (hardware: the video's own size)

    // Hardware H.264 (SceAvcdec): the decoder writes RGBA pictures straight into GPU memory.
    bool hw = false;
    SceAvcdecCtrl dec{};
    SceAvcdecQueryDecoderInfo decInfo{};
    SceUID decBlock = -1;
    bool libInit = false, decCreated = false;
    int nalLength = 0;             // 0: Annex B packets (start codes); else the AVCC length size
    std::vector<uint8_t> parameterSets;  // SPS and PPS from the container, as Annex B
    uint8_t* es = nullptr;         // one access unit, converted to Annex B
    size_t esCapacity = 0;
    bool reportedDecodeError = false;

    // Buffers: 0 free, 1 ready (pts set), 2 shown or retired (owned by the main thread).
    struct Buffer {
        void* raw = nullptr;
        uint8_t* data = nullptr;  // software: NV12, 256-aligned; hardware: RGBA; GPU-mapped either way
        bool cdram = false;       // from allocVideoFrameMemory (every frame buffer now), else vglAlloc
        int state = 0;
        double ptsMs = 0;
    } buffers[kBuffers];
    int bufferCount = kBuffers;
    Mutex m;

    SceUID thread = -1;
    std::atomic<bool> quit{false};
    std::atomic<double> targetMs{0};
    std::atomic<bool> seekRequested{false};
    std::atomic<double> seekToMs{0};
    std::atomic<bool> ended{false};
    std::atomic<double> lastDecodedMs{-1e9};  // written by the decoder, read by the main thread

    // A frame's time: its timestamp, else one frame after the previous (from where decoding started; AVI
    // frames often come without one, and counting from the "nothing decoded yet" mark dated every frame
    // far in the past, so none was ever shown).
    double frameTime(int64_t ts) const {
        if (ts != AV_NOPTS_VALUE) return ts * timeBase * 1000.0 - startMs;
        const double last = lastDecodedMs.load();
        return last < -1e8 ? seekBaseMs.load() : last + frameMs;
    }
    // The first hardware frames are checked for content: some memory the decoder does not write into.
    int checkedFrames = 0;
    bool outputSeen = false;
    std::atomic<bool> outputEmpty{false};

    static int entry(unsigned int, void* argp) {
        (*static_cast<Impl**>(argp))->run();
        return 0;
    }

    int freeBuffer() {
        std::lock_guard<Mutex> lock(m);
        for (int i = 0; i < bufferCount; ++i)
            if (buffers[i].state == 0) return i;
        return -1;
    }

    void dropReady() {
        std::lock_guard<Mutex> lock(m);
        for (int i = 0; i < bufferCount; ++i)
            if (buffers[i].state == 1) buffers[i].state = 0;
    }

    void markReady(int i, double ptsMs) {
        {
            std::lock_guard<Mutex> lock(m);
            buffers[i].ptsMs = ptsMs;
            buffers[i].state = 1;
        }
        if (!loggedReady) {
            loggedReady = true;
            say("video: first frame ready at " + std::to_string(static_cast<int>(ptsMs)) + " ms");
        }
    }

    // Waits for a free buffer (none while the main thread holds them all); -1 on quit or a seek.
    int waitFreeBuffer() {
        for (;;) {
            const int i = freeBuffer();
            if (i >= 0) return i;
            if (quit.load() || seekRequested.load()) return -1;
            sceKernelDelayThread(4000);
        }
    }

    // --- Hardware H.264 ---

    bool createDecoder() {
        if (decCreated) {
            sceAvcdecDeleteDecoder(&dec);
            decCreated = false;
        }
        dec.handle = 0;
        const int r = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &dec, &decInfo);
        decCreated = r >= 0;
        if (!decCreated) say("video: sceAvcdecCreateDecoder failed (" + hex(r) + ")");
        return decCreated;
    }

    // Opens the hardware decoder for a w x h stream. Reference frames: as many as memory allows, from 8 down.
    bool openHardware(int w, int h) {
        static int moduleState = 0;  // 0 not tried, 1 loaded, -1 unavailable
        if (moduleState == 0) moduleState = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC) >= 0 ? 1 : -1;
        if (moduleState != 1) {
            say("video: the H.264 decoder module could not load");
            return false;
        }
        const uint32_t hw16 = static_cast<uint32_t>(std::max(64, align16(w))), vh16 = static_cast<uint32_t>(std::max(64, align16(h)));
        // The decoder's working frames: video memory first (FFmpeg-vita's choice, and the decoder library
        // itself takes contiguous RAM, so at 720p there was none left for them), then contiguous RAM.
        auto allocWork = [this](uint32_t bytes) {
            const SceKernelMemBlockType types[] = {SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW};
            const uint32_t aligns[] = {0x40000u, 0x100000u};
            for (int k = 0; k < 2; ++k) {
                const uint32_t size = (bytes + aligns[k] - 1) & ~(aligns[k] - 1);
                SceKernelAllocMemBlockOpt opt;
                std::memset(&opt, 0, sizeof(opt));
                opt.size = sizeof(opt);
                opt.attr = 0x00000004;
                opt.alignment = aligns[k];
                const SceUID block = sceKernelAllocMemBlock("odv_avcdec", types[k], size, &opt);
                if (block < 0) continue;
                void* base = nullptr;
                sceKernelGetMemBlockBase(block, &base);
                decBlock = block;
                dec.frameBuf.pBuf = base;
                dec.frameBuf.size = size;
                return true;
            }
            return false;
        };
        std::string why;
        for (uint32_t refs : {8u, 5u, 3u}) {
            SceVideodecQueryInitInfoHwAvcdec init{};
            init.size = sizeof(init);
            init.horizontal = hw16;
            init.vertical = vh16;
            init.numOfRefFrames = refs;
            init.numOfStreams = 1;
            if (const int r = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init); r < 0) {
                why = "library " + hex(r);
                continue;
            }
            libInit = true;
            decInfo.horizontal = hw16;
            decInfo.vertical = vh16;
            decInfo.numOfRefFrames = refs;
            SceAvcdecDecoderInfo info{};
            if (const int r = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &decInfo, &info); r < 0) {
                why = "size query " + hex(r);
            } else if (!allocWork(info.frameMemSize)) {
                why = "no memory for " + std::to_string(info.frameMemSize / 1024) + " KiB of decoder frames";
            } else if (createDecoder()) {
                say("video: H.264 decoder ready (" + std::to_string(refs) + " reference frames, " +
                    std::to_string(info.frameMemSize / 1024) + " KiB)");
                return true;
            } else {
                why = "decoder creation";
                sceKernelFreeMemBlock(decBlock);
                decBlock = -1;
            }
            sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
            libInit = false;
        }
        say("video: the H.264 decoder could not start at " + std::to_string(w) + "x" + std::to_string(h) + " (" + why + "; free: " +
            freeSystemMemory() + ")");
        return false;
    }

    // avcC (MP4/MKV extradata): the length size and the SPS / PPS, kept as Annex B for keyframes.
    void readParameterSets(const uint8_t* x, int size) {
        parameterSets.clear();
        nalLength = 0;
        if (!x || size < 7) return;
        if (x[0] != 1) {
            // Already Annex B (some AVI / MKV files): used as it is.
            parameterSets.assign(x, x + size);
            return;
        }
        nalLength = (x[4] & 3) + 1;
        int p = 5;
        auto take = [&](int count) {
            for (int i = 0; i < count && p + 2 <= size; ++i) {
                const int len = (x[p] << 8) | x[p + 1];
                p += 2;
                if (p + len > size) return;
                parameterSets.insert(parameterSets.end(), {0, 0, 0, 1});
                parameterSets.insert(parameterSets.end(), x + p, x + p + len);
                p += len;
            }
        };
        take(x[5] & 0x1F);
        if (p < size) {
            const int pps = x[p++];
            take(pps);
        }
    }

    void ensureEs(size_t size) {
        if (size <= esCapacity) return;
        std::free(es);
        esCapacity = std::max(size, esCapacity * 2);
        es = static_cast<uint8_t*>(memalign(256, esCapacity));
    }

    // One packet through the hardware decoder; a finished picture goes to a free buffer.
    void decodeHardware(const AVPacket* pkt, double ptsMs) {
        const bool key = (pkt->flags & AV_PKT_FLAG_KEY) != 0;
        size_t size = 0;
        ensureEs(static_cast<size_t>(pkt->size) * 2 + parameterSets.size() + 64);
        if (!es) return;
        if (key && !parameterSets.empty()) {
            std::memcpy(es, parameterSets.data(), parameterSets.size());
            size = parameterSets.size();
        }
        if (nalLength == 0) {
            std::memcpy(es + size, pkt->data, static_cast<size_t>(pkt->size));
            size += static_cast<size_t>(pkt->size);
        } else {
            // AVCC: each NAL unit's length prefix becomes a start code.
            int p = 0;
            while (p + nalLength <= pkt->size) {
                uint32_t len = 0;
                for (int i = 0; i < nalLength; ++i) len = (len << 8) | pkt->data[p + i];
                p += nalLength;
                if (len == 0 || p + static_cast<int>(len) > pkt->size) break;
                ensureEs(size + len + 4);
                es[size++] = 0;
                es[size++] = 0;
                es[size++] = 0;
                es[size++] = 1;
                std::memcpy(es + size, pkt->data + p, len);
                size += len;
                p += static_cast<int>(len);
            }
        }
        if (size == 0) return;

        const int i = waitFreeBuffer();
        if (i < 0) return;
        SceAvcdecAu au{};
        au.es.pBuf = es;
        au.es.size = static_cast<uint32_t>(size);
        au.dts.upper = au.dts.lower = kNoTimestamp;
        if (ptsMs >= 0) {
            const uint64_t t = static_cast<uint64_t>(ptsMs);
            au.pts.upper = static_cast<uint32_t>(t >> 32);
            au.pts.lower = static_cast<uint32_t>(t);
        } else {
            au.pts.upper = au.pts.lower = kNoTimestamp;
        }
        SceAvcdecPicture picture{};
        picture.size = sizeof(picture);
        picture.frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
        picture.frame.framePitch = static_cast<uint32_t>(width);
        picture.frame.frameWidth = static_cast<uint32_t>(width);
        picture.frame.frameHeight = static_cast<uint32_t>(height);
        picture.frame.opt.rgba.alpha = 0xFF;  // opaque (0 would be invisible when blended)
        picture.frame.pPicture[0] = buffers[i].data;
        SceAvcdecPicture* pictures[1] = {&picture};
        SceAvcdecArrayPicture array{};
        array.numOfElm = 1;
        array.pPicture = pictures;
        const int r = sceAvcdecDecode(&dec, &au, &array);
        if (r < 0) {
            if (!reportedDecodeError) say("video: sceAvcdecDecode failed (" + hex(r) + ")");
            reportedDecodeError = true;
            return;
        }
        if (array.numOfOutput < 1) return;  // the decoder holds the picture back (reordering)
        double outMs;
        if (picture.info.pts.upper == kNoTimestamp && picture.info.pts.lower == kNoTimestamp)
            outMs = frameTime(AV_NOPTS_VALUE);
        else
            outMs = static_cast<double>((static_cast<uint64_t>(picture.info.pts.upper) << 32) | picture.info.pts.lower);
        lastDecodedMs = outMs;
        if (!outputSeen) {
            const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
            if (!frameLooksEmpty(buffers[i].data, bytes)) {
                outputSeen = true;
            } else if (++checkedFrames >= 12) {
                say("video: the hardware decoder's frames are empty in this memory");
                outputEmpty = true;
                ended = true;
                return;
            } else {
                return;  // not shown: it would be black
            }
        }
        if (outMs < targetMs.load() - 40) return;  // already late: the buffer stays free
        markReady(i, outMs);
    }

    // --- Software (ffmpeg) ---

    // Converts the decoded frame into a free buffer (false when none is free).
    bool store(double ptsMs) {
        const int i = freeBuffer();
        if (i < 0) return false;
        Buffer& b = buffers[i];
        // The converter follows the frame as it really is (format and size), not what the header said.
        sws = sws_getCachedContext(sws, decoded->width, decoded->height, static_cast<AVPixelFormat>(decoded->format), shownW, shownH,
                                   AV_PIX_FMT_NV12, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) {
            if (!loggedConvert) say("video: frames in " + std::string(av_get_pix_fmt_name(static_cast<AVPixelFormat>(decoded->format))) +
                                    " cannot be converted");
            loggedConvert = true;
            return true;  // dropped
        }
        uint8_t* dst[4] = {b.data, b.data + static_cast<size_t>(width) * height, nullptr, nullptr};
        int stride[4] = {width, width, 0, 0};
        sws_scale(sws, decoded->data, decoded->linesize, 0, decoded->height, dst, stride);
        // Written through the CPU cache: out to memory before the GPU reads it.
        const SceSize written = static_cast<SceSize>(static_cast<size_t>(width) * height * 3 / 2);
        sceKernelSyncVMDomain(sceKernelFindMemBlockByAddr(b.data, 0), b.data, (written + 0xFFF) & ~0xFFFu);
        if (!loggedConvert) {
            loggedConvert = true;
            say("video: first frame converted (" + std::string(av_get_pix_fmt_name(static_cast<AVPixelFormat>(decoded->format))) + ")");
        }
        markReady(i, ptsMs);
        return true;
    }

    void decodeSoftware() {
        if (avcodec_send_packet(codec, packet) < 0) return;
        while (!quit.load() && avcodec_receive_frame(codec, decoded) == 0) {
            int64_t pts = decoded->best_effort_timestamp;
            if (pts == AV_NOPTS_VALUE) pts = decoded->pts;
            if (pts == AV_NOPTS_VALUE) pts = decoded->pkt_dts;
            const double ptsMs = frameTime(pts);
            lastDecodedMs = ptsMs;
            if (!loggedDecoded) {
                loggedDecoded = true;
                say("video: first decoded frame at " + std::to_string(static_cast<int>(ptsMs)) + " ms" +
                    (pts == AV_NOPTS_VALUE ? " (no timestamp)" : "") + ", clock at " + std::to_string(static_cast<int>(targetMs.load())) +
                    " ms");
            }
            // Behind the clock: not converted (catching up costs only the decode).
            if (ptsMs < targetMs.load() - 40) continue;
            while (!quit.load() && !store(ptsMs)) {
                if (seekRequested.load()) break;
                sceKernelDelayThread(4000);
            }
        }
    }

    void doSeek(double ms) {
        const int64_t ts = static_cast<int64_t>(std::max(0.0, ms) / 1000.0 / timeBase);
        av_seek_frame(fmt, stream, ts, AVSEEK_FLAG_BACKWARD);
        if (codec) avcodec_flush_buffers(codec);
        if (hw) createDecoder();  // a clean decoder for the keyframe the seek landed on
        dropReady();
        seekBaseMs = std::max(0.0, ms);
        lastDecodedMs = -1e9;
        ended = false;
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
            if (packet->stream_index == stream) {
                if (hw) {
                    const int64_t pts = packet->pts != AV_NOPTS_VALUE ? packet->pts : packet->dts;
                    decodeHardware(packet, pts != AV_NOPTS_VALUE ? std::max(0.0, frameTime(pts)) : -1.0);
                } else {
                    decodeSoftware();
                }
            }
            av_packet_unref(packet);
        }
    }

    // False when the decoder thread would not stop: then nothing is freed (it may still use it all).
    bool release() {
        if (thread >= 0) {
            quit = true;
            if (!joinVideoThread(thread, 1500)) {
                thread = -1;
                return false;
            }
            thread = -1;
        }
        if (sws) sws_freeContext(sws);
        if (decoded) av_frame_free(&decoded);
        if (packet) av_packet_free(&packet);
        if (codec) avcodec_free_context(&codec);
        if (fmt) avformat_close_input(&fmt);
        if (decCreated) sceAvcdecDeleteDecoder(&dec);
        decCreated = false;
        if (decBlock >= 0) sceKernelFreeMemBlock(decBlock);
        decBlock = -1;
        if (libInit) sceVideodecTermLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC);
        libInit = false;
        std::free(es);
        es = nullptr;
        for (auto& b : buffers) {
            if (!b.raw) continue;
            if (b.cdram) freeVideoFrameMemory(b.raw);
            else vglFree(b.raw);
            b.raw = nullptr;
        }
        sws = nullptr;
        return true;
    }
};

FfmpegVideo::~FfmpegVideo() { close(); }

bool FfmpegVideo::supported(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
#ifdef ODV_FFMPEG_FULL
    // FFmpeg-vita: every container osu! beatmaps use, MP4 and FLV included (H.264 still goes to the
    // hardware decoder).
    return ext == "avi" || ext == "mkv" || ext == "wmv" || ext == "asf" || ext == "ogv" || ext == "divx" || ext == "xvid" ||
           ext == "mp4" || ext == "m4v" || ext == "mov" || ext == "3gp" || ext == "flv" || ext == "f4v" || ext == "mpg" ||
           ext == "mpeg" || ext == "webm" || ext == "ts";
#else
    return ext == "avi" || ext == "mkv" || ext == "wmv" || ext == "asf" || ext == "ogv" || ext == "divx" || ext == "xvid";
#endif
}

bool FfmpegVideo::open(const std::string& path) {
    close();
    auto* I = new Impl;
    auto fail = [&](const std::string& why) {
        say("video: " + path + ": " + why);
        I->release();
        delete I;
        return false;
    };
    // "file:" keeps ffmpeg from reading "ux0:" as the name of a network protocol (which it does not know,
    // so no video ever opened).
    // Little probing: the AVI / Matroska headers already give the stream's codec and size, and the default
    // (5 MB and 5 s of the file, decoding as it goes) is slow on the memory card.
    AVDictionary* options = nullptr;
    av_dict_set(&options, "probesize", "262144", 0);
    av_dict_set(&options, "analyzeduration", "500000", 0);
    const int openResult = avformat_open_input(&I->fmt, ("file:" + path).c_str(), nullptr, &options);
    av_dict_free(&options);
    if (openResult < 0) return fail("cannot open (" + errText(openResult) + ")");
    say("video: file opened");
    I->fmt->probesize = 262144;
    I->fmt->max_analyze_duration = 500000;
    // Only the picture is used: every other stream (the audio) is skipped while reading.
    int best = av_find_best_stream(I->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    for (unsigned i = 0; i < I->fmt->nb_streams; ++i)
        if (static_cast<int>(i) != best) I->fmt->streams[i]->discard = AVDISCARD_ALL;
    // The AVI / Matroska header usually gives the codec and picture size already: then the file is not
    // scanned for more (on the memory card that scan can take many seconds).
    const AVCodecParameters* header = best >= 0 ? I->fmt->streams[best]->codecpar : nullptr;
    if (!header || header->codec_id == AV_CODEC_ID_NONE || header->width <= 0 || header->height <= 0) {
        say("video: the header lacks the picture details, reading the file for them");
        if (const int r = avformat_find_stream_info(I->fmt, nullptr); r < 0) return fail("cannot read (" + errText(r) + ")");
        best = av_find_best_stream(I->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    }
    I->stream = best;
    if (I->stream < 0) return fail("no video stream");
    AVStream* st = I->fmt->streams[I->stream];
    I->timeBase = av_q2d(st->time_base);
    if (st->start_time != AV_NOPTS_VALUE && st->start_time > 0) I->startMs = st->start_time * I->timeBase * 1000.0;
    if (st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0) I->frameMs = 1000.0 / av_q2d(st->avg_frame_rate);
    else if (st->r_frame_rate.num > 0 && st->r_frame_rate.den > 0) I->frameMs = 1000.0 / av_q2d(st->r_frame_rate);
    const AVCodecParameters* par = st->codecpar;
    const int srcW = par->width, srcH = par->height;
    if (srcW <= 0 || srcH <= 0) return fail("no picture size");

    if (par->codec_id == AV_CODEC_ID_H264) {
        // H.264: the Vita's hardware decoder (VitaSDK's ffmpeg has no software one).
        if (srcW > kMaxHwWidth || srcH > kMaxHwHeight) return fail("H.264 larger than 1920x1088");
        I->hw = true;
        I->width = align16(srcW);
        I->height = align16(srcH);
        I->shownW = srcW;
        I->shownH = srcH;
        I->readParameterSets(par->extradata, par->extradata_size);
        I->bufferCount = 4;  // RGBA frames are big: two queued, one shown, one the GPU may still read
        if (!I->openHardware(srcW, srcH)) return fail("the H.264 decoder could not start");
        const size_t bytes = static_cast<size_t>(I->width) * I->height * 4;
        for (int i = 0; i < I->bufferCount; ++i) {
            auto& b = I->buffers[i];
            b.raw = allocVideoFrameMemory(bytes);
            if (!b.raw) return fail("not enough video memory for " + std::to_string(srcW) + "x" + std::to_string(srcH) + " frames");
            b.data = static_cast<uint8_t*>(b.raw);
            b.cdram = true;
        }
        I->packet = av_packet_alloc();
        if (!I->packet) return fail("out of memory");
    } else {
        const AVCodec* dec = avcodec_find_decoder(par->codec_id);
        if (!dec) return fail(std::string("no decoder for ") + avcodec_get_name(par->codec_id));
        I->codec = avcodec_alloc_context3(dec);
        if (!I->codec || avcodec_parameters_to_context(I->codec, par) < 0) return fail("decoder setup failed");
        I->codec->thread_count = 1;  // decoded on our own thread
        // Large videos are decoded at half (or quarter) size by the decoder itself ("lowres"): a 720p MPEG-4
        // video at full size was far too slow for one core and played at a few frames a second. The
        // background is dimmed and drawn at screen size, so 640x360 looks the same.
        int lowres = 0;
        while (lowres < dec->max_lowres && ((srcW >> lowres) > kMaxSoftWidth || (srcH >> lowres) > kMaxSoftHeight)) ++lowres;
        I->codec->lowres = lowres;
        I->codec->flags2 |= AV_CODEC_FLAG2_FAST;
        if (const int r = avcodec_open2(I->codec, dec, nullptr); r < 0) return fail("decoder failed (" + errText(r) + ")");
        const int decW = (srcW + (1 << lowres) - 1) >> lowres, decH = (srcH + (1 << lowres) - 1) >> lowres;
        // The picture keeps its decoded size (no scaling on the CPU, unless it is larger than the screen); the
        // buffers are padded to multiples of 16 and the GPU draws only the picture.
        const double scale = std::min(1.0, std::min(static_cast<double>(kMaxWidth) / decW, static_cast<double>(kMaxHeight) / decH));
        I->shownW = std::max(16, static_cast<int>(decW * scale) & ~1);
        I->shownH = std::max(16, static_cast<int>(decH * scale) & ~1);
        I->width = align16(I->shownW);
        I->height = align16(I->shownH);
        if (lowres > 0) say("video: decoded at 1/" + std::to_string(1 << lowres) + " size (" + std::to_string(decW) + "x" +
                            std::to_string(decH) + ") to play smoothly");
        // The converter is made from the first decoded frame (the header may not name the pixel format).
        I->decoded = av_frame_alloc();
        I->packet = av_packet_alloc();
        if (!I->decoded || !I->packet) return fail("out of memory");
        say("video: decoder ready, allocating frames");
        // Frame buffers from the kernel in cached RAM mapped for the GPU (allocCpuFrameMemory): the converter
        // writes them on the CPU. (Not vitaGL's allocator: this runs on the opening thread, beside the main one.)
        const size_t bytes = static_cast<size_t>(I->width) * I->height * 3 / 2;
        for (auto& b : I->buffers) {
            b.raw = allocCpuFrameMemory(bytes);
            if (!b.raw) return fail("out of memory for frames");
            b.data = static_cast<uint8_t*>(b.raw);
            b.cdram = true;
        }
    }
    say("video: frames allocated, starting the decoder thread");
    I->thread = sceKernelCreateThread("odv_video", reinterpret_cast<SceKernelThreadEntry>(&Impl::entry), 0x10000100 + 15, 0x40000,
                                      0, 0x40000 /* core 2: free during gameplay */, nullptr);
    if (I->thread < 0) return fail("cannot start its thread");
    Impl* self = I;
    sceKernelStartThread(I->thread, sizeof(self), &self);
    impl_ = I;
    opened_ = true;
    say("video: " + path + ": " + avcodec_get_name(par->codec_id) + " " + std::to_string(srcW) + "x" + std::to_string(srcH) +
        (I->hw ? " (hardware decoder)" : " (software decoder)"));
    return true;
}

void FfmpegVideo::close() {
    if (texture_) glFinish();  // the GPU may still be reading a frame about to be freed
    if (texture_) {
        GLuint t = texture_;
        glBindTexture(GL_TEXTURE_2D, t);
        if (ownData_) vglOverloadTexDataPointer(GL_TEXTURE_2D, ownData_);
        glDeleteTextures(1, &t);
        texture_ = 0;
        ownData_ = nullptr;
    }
    if (impl_) {
        if (impl_->release()) delete impl_;  // else left for the stuck thread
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
        for (int i = 0; i < I.bufferCount; ++i)
            if (I.buffers[i].state == 1 && I.buffers[i].ptsMs <= videoTimeMs + 8 && I.buffers[i].ptsMs > best) {
                best = I.buffers[i].ptsMs;
                pick = i;
            }
        if (pick >= 0) {
            for (int i = 0; i < I.bufferCount; ++i)
                if (I.buffers[i].state == 1 && I.buffers[i].ptsMs < best) I.buffers[i].state = 0;
            I.buffers[pick].state = 2;
            // The previously shown buffer is retired; the one retired before it is free again. With four
            // buffers (hardware) only one retired frame is kept.
            const int keep = I.bufferCount >= 5 ? 2 : 1;
            if (retired_[keep - 1] >= 0) I.buffers[retired_[keep - 1]].state = 0;
            if (keep == 2) retired_[1] = retired_[0];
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
        // Its own small storage; the descriptor is pointed at each frame below.
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        ownData_ = vglGetTexDataPointer(GL_TEXTURE_2D);
        texture_ = t;
    }
    glBindTexture(GL_TEXTURE_2D, texture_);
    // Hardware: RGBA bytes (ABGR as a 32-bit word); software: NV12 (Y, then interleaved U/V), BT.601.
    // (GXM names the two-plane formats by the opposite order: NV12, U before V, is its "YVU".)
    showVideoFrame(I.buffers[pick].data, I.hw ? SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR : SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC0, I.width,
                   I.height);
    if (!loggedFrame_) {
        loggedFrame_ = true;
        say("video: first frame shown (" + std::to_string(I.width) + "x" + std::to_string(I.height) + ")");
    }
    shown_ = pick;
}

bool FfmpegVideo::outputEmpty() const { return impl_ && impl_->outputEmpty.load(); }

gfx::TextureRegion FfmpegVideo::frame() const {
    gfx::TextureRegion r;
    if (!impl_ || !texture_ || shown_ < 0) return r;
    r.texture = texture_;
    r.width = impl_->shownW;
    r.height = impl_->shownH;
    // Hardware frames are padded to multiples of 16: only the picture is drawn.
    r.u1 = static_cast<float>(impl_->shownW) / static_cast<float>(impl_->width);
    r.v1 = static_cast<float>(impl_->shownH) / static_cast<float>(impl_->height);
    return r;
}

} // namespace odv
