/*
 * Emscripten WebAssembly fiber coroutine backend for QEMU 9.2.2 (`xtensa-softmmu`).
 * Uses `<emscripten/fiber.h>` (`-sASYNCIFY=1`) to provide per-coroutine C + Asyncify stacks.
 */

#include "qemu/osdep.h"
#include "qemu/coroutine_int.h"
#include "qemu/coroutine-tls.h"

#include <emscripten.h>
#include <emscripten/fiber.h>

#define WASM_CO_C_STACK_SIZE       (512 * 1024)
#define WASM_CO_ASYNCIFY_SIZE      (128 * 1024)

static void *wasm_aligned_alloc16(size_t size)
{
    void *ptr = NULL;
    if (posix_memalign(&ptr, 16, size) != 0 || !ptr) {
        abort();
    }
    memset(ptr, 0, size);
    return ptr;
}

typedef struct {
    Coroutine base;
    void *c_stack;
    size_t c_stack_size;
    void *async_stack;
    size_t async_stack_size;
    emscripten_fiber_t fiber;
    CoroutineAction incoming_action;
    bool initialized;
} CoroutineWasm;

QEMU_DEFINE_STATIC_CO_TLS(Coroutine *, current);
QEMU_DEFINE_STATIC_CO_TLS(CoroutineWasm, leader);

static void ensure_leader_initialized(CoroutineWasm *ldr)
{
    if (!ldr->initialized) {
        ldr->async_stack_size = WASM_CO_ASYNCIFY_SIZE;
        ldr->async_stack = wasm_aligned_alloc16(ldr->async_stack_size);
        emscripten_fiber_init_from_current_context(
            &ldr->fiber, ldr->async_stack, ldr->async_stack_size
        );
        ldr->initialized = true;
    }
}

static void coroutine_wasm_trampoline(void *arg)
{
    CoroutineWasm *co = (CoroutineWasm *)arg;
    while (true) {
        co->base.entry(co->base.entry_arg);
        qemu_coroutine_switch(&co->base, co->base.caller, COROUTINE_TERMINATE);
    }
}

Coroutine *qemu_coroutine_new(void)
{
    CoroutineWasm *co = g_malloc0(sizeof(*co));
    co->c_stack_size = WASM_CO_C_STACK_SIZE;
    co->async_stack_size = WASM_CO_ASYNCIFY_SIZE;
    co->c_stack = wasm_aligned_alloc16(co->c_stack_size);
    co->async_stack = wasm_aligned_alloc16(co->async_stack_size);
    emscripten_fiber_init(
        &co->fiber,
        coroutine_wasm_trampoline,
        co,
        co->c_stack,
        co->c_stack_size,
        co->async_stack,
        co->async_stack_size
    );
    co->initialized = true;
    return &co->base;
}

void qemu_coroutine_delete(Coroutine *co_)
{
    CoroutineWasm *co = DO_UPCAST(CoroutineWasm, base, co_);
    free(co->c_stack);
    free(co->async_stack);
    g_free(co);
}

CoroutineAction __attribute__((noinline))
qemu_coroutine_switch(Coroutine *from_, Coroutine *to_, CoroutineAction action)
{
    CoroutineWasm *from = DO_UPCAST(CoroutineWasm, base, from_);
    CoroutineWasm *to = DO_UPCAST(CoroutineWasm, base, to_);

    ensure_leader_initialized(get_ptr_leader());
    ensure_leader_initialized(from);
    ensure_leader_initialized(to);

    to->incoming_action = action;
    set_current(to_);
    emscripten_fiber_swap(&from->fiber, &to->fiber);
    return from->incoming_action;
}

Coroutine *qemu_coroutine_self(void)
{
    Coroutine *self = get_current();
    CoroutineWasm *leaderp = get_ptr_leader();
    ensure_leader_initialized(leaderp);
    if (!self) {
        self = &leaderp->base;
        set_current(self);
    }
    return self;
}

bool qemu_in_coroutine(void)
{
    Coroutine *self = get_current();
    return self && self->caller;
}

/* POSIX privilege-drop stub unused in browser sandbox (os-posix.c references initgroups) */
#include <grp.h>
int initgroups(const char *user, gid_t group)
{
    (void)user;
    (void)group;
    return 0;
}
