// Fails if render() ever allocates, frees or takes a lock. Linux only: it intercepts libc.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <pthread.h>

#include <cstdlib>

#include "Harness.h"

static thread_local bool inRender = false;
static thread_local long violations = 0;
extern "C" {
void* __libc_malloc(size_t);
void __libc_free(void*);
void* __libc_realloc(void*, size_t);
void* __libc_calloc(size_t, size_t);
void* malloc(size_t n) { violations += inRender; return __libc_malloc(n); }
void free(void* p) { violations += inRender; __libc_free(p); }
void* realloc(void* p, size_t n) { violations += inRender; return __libc_realloc(p, n); }
void* calloc(size_t a, size_t b) { violations += inRender; return __libc_calloc(a, b); }
int pthread_mutex_lock(pthread_mutex_t* m) {
    using Fn = int (*)(pthread_mutex_t*);
    static Fn real = reinterpret_cast<Fn>(dlsym(RTLD_NEXT, "pthread_mutex_lock"));
    violations += inRender;
    return real(m);
}
}

int main() {
    inRender = true;  // prove the trap works
    void* volatile p = malloc(16);
    free(p);
    static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&m);
    inRender = false;
    pthread_mutex_unlock(&m);
    if (violations < 3) return std::puts("trap not working"), 1;
    violations = 0;

    Harness h;
    RandomEditor ed{h, std::mt19937(3), {}};
    const auto demo = buildDemo(h.rack());
    ed.protect = {demo.out, demo.synth};
    ed.everything = ed.songs = true;
    ed.maxDevices = 40;
    h.engine->setPlaying(true);
    h.engine->start();
    float l[512], r[512];
    float* o[2] = {l, r};
    for (int i = 0; i < 20000; ++i) {
        ed.step();
        h.engine->sendMidi({0x90, static_cast<std::uint8_t>(30 + i % 60), 80});
        inRender = true;
        h.engine->hostParam(demo.synth, 0, 200.f + static_cast<float>(i % 1000), i % 512);
        h.engine->hostMidi({0x80, static_cast<std::uint8_t>(30 + i % 60), 0}, i % 100);
        h.engine->render(nullptr, o, 1 + i % 512);
        inRender = false;
        h.engine->pump();
    }
    std::printf("%ld edits, %ld real-time violations\n", ed.accepted, violations);
    return violations != 0;
}
