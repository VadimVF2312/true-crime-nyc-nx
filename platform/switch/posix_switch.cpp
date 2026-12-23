// POSIX calls the shared runtime uses that devkitA64's newlib does not provide, and the stand-ins for the Linux-only
// sampling profiler.
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <mutex>

namespace {
std::mutex g_pread_lock;  // lseek + read must not interleave between the disc reader's threads
}

extern "C" {

// kernel/disc.cpp reads the disc image at absolute offsets from several guest threads
ssize_t pread(int fd, void* buf, size_t count, off_t offset) {
    std::lock_guard lock(g_pread_lock);
    const off_t saved = lseek(fd, 0, SEEK_CUR);
    if (lseek(fd, offset, SEEK_SET) < 0) return -1;
    const ssize_t n = read(fd, buf, count);
    const int err = errno;
    if (saved >= 0) lseek(fd, saved, SEEK_SET);
    errno = err;
    return n;
}

// app/settings_store.cpp locks the settings file against a second game process; the Switch only ever runs one
int flock(int, int) { return 0; }

}  // extern "C"

namespace sampler {
void StartCurrentThread(const char*) {}
void DumpAll() {}
}  // namespace sampler

// newlib's pthread_detach (libsysbase) forwards to this weak hook, which libnx does not provide, and returns
// ENOSYS without it: every std::thread(...).detach() then throws std::system_error ("Function not implemented"),
// seen on hardware at the kernel clock thread. A detached thread here keeps its libnx Thread object (handle and
// a 64-byte record) until the process exits; the runtime detaches a fixed handful of long-lived threads, so
// nothing accumulates.
extern "C" int __syscall_thread_detach(struct __pthread_t* thread) {
    (void)thread;
    return 0;
}
