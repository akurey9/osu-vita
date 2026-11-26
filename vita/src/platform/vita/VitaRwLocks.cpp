// pthread read-write locks for OpenSSL on the Vita.
//
// OpenSSL 1.1.1 creates a pthread rwlock for every SSL, BIO, certificate (118 in the CA list), X509 store
// and random generator (CRYPTO_THREAD_lock_new). VitaSDK's pthread-embedded builds each one from several
// kernel objects (mutexes, a condition, semaphores), and on hardware lock creation started failing:
// downloads stopped with "BIO_new: malloc failure" and then "ssl_cert_dup: malloc failure" while 114 MB of
// heap were free (OpenSSL reports a failed lock creation as a malloc failure).
//
// These definitions replace pthread-embedded's rwlock functions (each lives in its own object file of
// libpthread.a, so the linker takes ours and never pulls theirs): every rwlock is the same single
// recursive kernel mutex. Creating a lock costs nothing and cannot fail. OpenSSL never waits on another
// thread while holding a lock, so one shared recursive lock cannot deadlock, and OpenSSL's few threads here
// (the downloader's) take it only briefly.

#include <errno.h>
#include <stdint.h>
#include <pthread.h>
#include <psp2/kernel/threadmgr.h>

namespace {

SceUID sharedLock() {
    static const SceUID id = sceKernelCreateMutex("odv_ossl_lock", SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, nullptr);
    return id;
}
// Created before main, while only one thread runs (function-local statics are not guarded reliably in this
// static build: see platform/Mutex.h).
const SceUID kCreatedAtStartup = sharedLock();

pthread_rwlock_t marker() { return reinterpret_cast<pthread_rwlock_t>(static_cast<uintptr_t>(1)); }

} // namespace

extern "C" {

int pthread_rwlock_init(pthread_rwlock_t* lock, const pthread_rwlockattr_t*) {
    if (!lock) return EINVAL;
    (void)kCreatedAtStartup;
    *lock = marker();
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    *lock = nullptr;
    return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    return sceKernelLockMutex(sharedLock(), 1, nullptr) < 0 ? EINVAL : 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    return sceKernelLockMutex(sharedLock(), 1, nullptr) < 0 ? EINVAL : 0;
}

int pthread_rwlock_tryrdlock(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    return sceKernelTryLockMutex(sharedLock(), 1) < 0 ? EBUSY : 0;
}

int pthread_rwlock_trywrlock(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    return sceKernelTryLockMutex(sharedLock(), 1) < 0 ? EBUSY : 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t* lock) {
    if (!lock) return EINVAL;
    return sceKernelUnlockMutex(sharedLock(), 1) < 0 ? EPERM : 0;
}

} // extern "C"
