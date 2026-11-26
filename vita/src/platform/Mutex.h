#pragma once
// A mutex that really locks on the Vita.
//
// libstdc++ decides at run time whether threads exist (__gthread_active_p) from a weak reference to
// __pthread_key_create. VitaSDK's pthread library does not define that symbol, so in the static Vita
// build every std::mutex::lock()/unlock() compiled to nothing: the audio thread, the music loader and the
// main thread shared the music stream and the sound voices with no locking at all. (Found from a crash
// dump: the audio thread called into a Resampler that the main thread had already freed.)
//
// On the Vita this wraps a kernel mutex (sceKernelCreateMutex); elsewhere it is std::mutex. It meets
// BasicLockable, so std::lock_guard<odv::Mutex> works.

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#else
#include <mutex>
#endif

namespace odv {

#if defined(__vita__)
class Mutex {
public:
    Mutex() { id_ = sceKernelCreateMutex("odv_mutex", 0, 0, nullptr); }
    ~Mutex() {
        if (id_ >= 0) sceKernelDeleteMutex(id_);
    }
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;

    void lock() {
        if (id_ >= 0) sceKernelLockMutex(id_, 1, nullptr);
    }
    void unlock() {
        if (id_ >= 0) sceKernelUnlockMutex(id_, 1);
    }
    bool valid() const { return id_ >= 0; }

private:
    SceUID id_ = -1;
};
#else
class Mutex {
public:
    void lock() { m_.lock(); }
    void unlock() { m_.unlock(); }
    bool valid() const { return true; }

private:
    std::mutex m_;
};
#endif

} // namespace odv
