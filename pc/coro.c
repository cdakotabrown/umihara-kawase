/* See coro.h. What a switch must keep is what a function call must keep: the callee-saved registers, the stack pointer and the
 * floating point control words; on Windows also the stack's limits in the thread's TIB, which the system checks when a function with
 * large locals probes its stack and when it unwinds. */
#if defined __APPLE__ && !defined _XOPEN_SOURCE
#define _XOPEN_SOURCE 600                             /* before any header, or <ucontext.h> refuses */
#define _DARWIN_C_SOURCE
#endif
#include "coro.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if !defined CORO_PORTABLE && (defined __GNUC__ || defined __clang__)
#if defined __x86_64__ && defined _WIN32
#define CORO_ASM "x86-64 Windows"
#elif defined __x86_64__ && !defined __ILP32__
#define CORO_ASM "x86-64"
#elif defined __aarch64__ && !defined _WIN32 && !defined __ILP32__
#define CORO_ASM "ARM64"
#endif
#endif

#ifdef CORO_ASM
/* void coro_swap(void **save, void *to): push the registers, *save = stack pointer, stack pointer = to, pop the registers, return */
void coro_swap(void **save, void *to);

#define STR2(x) #x
#define STR(x) STR2(x)
#define SYMBOL STR(__USER_LABEL_PREFIX__) "coro_swap"

#if defined __x86_64__ && defined _WIN32
__asm__(
    ".text\n.p2align 4\n.globl " SYMBOL "\n" SYMBOL ":\n"
    "  pushq %rbp\n  pushq %rbx\n  pushq %rdi\n  pushq %rsi\n  pushq %r12\n  pushq %r13\n  pushq %r14\n  pushq %r15\n"
    "  movq %gs:0x30, %r10\n"                         /* the TIB */
    "  subq $168, %rsp\n"
    "  movups %xmm6, (%rsp)\n    movups %xmm7, 16(%rsp)\n   movups %xmm8, 32(%rsp)\n   movups %xmm9, 48(%rsp)\n"
    "  movups %xmm10, 64(%rsp)\n movups %xmm11, 80(%rsp)\n  movups %xmm12, 96(%rsp)\n  movups %xmm13, 112(%rsp)\n"
    "  movups %xmm14, 128(%rsp)\n movups %xmm15, 144(%rsp)\n"
    "  movq 0x08(%r10), %rax\n   movq %rax, 160(%rsp)\n"            /* StackBase, the high end */
    "  pushq 0x1478(%r10)\n  pushq 0x10(%r10)\n"                    /* DeallocationStack, StackLimit */
    "  subq $8, %rsp\n  stmxcsr (%rsp)\n  fnstcw 4(%rsp)\n"
    "  movq %rsp, (%rcx)\n"
    "  movq %rdx, %rsp\n"
    "  ldmxcsr (%rsp)\n  fldcw 4(%rsp)\n  addq $8, %rsp\n"
    "  popq 0x10(%r10)\n  popq 0x1478(%r10)\n"
    "  movq 160(%rsp), %rax\n    movq %rax, 0x08(%r10)\n"
    "  movups (%rsp), %xmm6\n    movups 16(%rsp), %xmm7\n   movups 32(%rsp), %xmm8\n   movups 48(%rsp), %xmm9\n"
    "  movups 64(%rsp), %xmm10\n movups 80(%rsp), %xmm11\n  movups 96(%rsp), %xmm12\n  movups 112(%rsp), %xmm13\n"
    "  movups 128(%rsp), %xmm14\n movups 144(%rsp), %xmm15\n"
    "  addq $168, %rsp\n"
    "  popq %r15\n  popq %r14\n  popq %r13\n  popq %r12\n  popq %rsi\n  popq %rdi\n  popq %rbx\n  popq %rbp\n"
    "  ret\n");
/* words: 0 control words, 1 StackLimit, 2 DeallocationStack, 3-22 xmm6-15, 23 StackBase, 24-31 registers, 32 return address */
static void *first_frame(char *low, char *high, void (*entry)(void)) {
    uint64_t *sp = (uint64_t *)((uintptr_t)high & ~(uintptr_t)15) - 6 - 32;   /* above it: no caller, and its 32 bytes of home space */
    memset(sp, 0, 38 * 8);
    sp[0] = 0x027F00001F80;                           /* the defaults of Windows: x87 $027F, SSE $1F80 */
    sp[1] = sp[2] = (uintptr_t)low;
    sp[23] = (uintptr_t)high;
    sp[32] = (uintptr_t)entry;                        /* after `ret` the stack pointer is 8 below a multiple of 16, as after a call */
    return sp;
}

#elif defined __x86_64__
__asm__(
    ".text\n.p2align 4\n.globl " SYMBOL "\n" SYMBOL ":\n"
    "  pushq %rbp\n  pushq %rbx\n  pushq %r12\n  pushq %r13\n  pushq %r14\n  pushq %r15\n"
    "  subq $8, %rsp\n  stmxcsr (%rsp)\n  fnstcw 4(%rsp)\n"
    "  movq %rsp, (%rdi)\n"
    "  movq %rsi, %rsp\n"
    "  ldmxcsr (%rsp)\n  fldcw 4(%rsp)\n  addq $8, %rsp\n"
    "  popq %r15\n  popq %r14\n  popq %r13\n  popq %r12\n  popq %rbx\n  popq %rbp\n"
    "  ret\n");
/* words: 0 control words, 1-6 registers, 7 return address */
static void *first_frame(char *low, char *high, void (*entry)(void)) {
    (void)low;
    uint64_t *sp = (uint64_t *)((uintptr_t)high & ~(uintptr_t)15) - 2 - 8 + 1;
    memset(sp, 0, 9 * 8);
    sp[0] = 0x037F00001F80;                           /* x87 $037F, SSE $1F80 */
    sp[7] = (uintptr_t)entry;                         /* after `ret` the stack pointer is 8 below a multiple of 16, as after a call */
    return sp;
}

#else
__asm__(
    ".text\n.p2align 2\n.globl " SYMBOL "\n" SYMBOL ":\n"
    "  sub sp, sp, #160\n"
    "  stp x19, x20, [sp]\n  stp x21, x22, [sp, #16]\n  stp x23, x24, [sp, #32]\n  stp x25, x26, [sp, #48]\n"
    "  stp x27, x28, [sp, #64]\n  stp x29, x30, [sp, #80]\n"
    "  stp d8, d9, [sp, #96]\n  stp d10, d11, [sp, #112]\n  stp d12, d13, [sp, #128]\n  stp d14, d15, [sp, #144]\n"
    "  mov x9, sp\n  str x9, [x0]\n"
    "  mov sp, x1\n"
    "  ldp x19, x20, [sp]\n  ldp x21, x22, [sp, #16]\n  ldp x23, x24, [sp, #32]\n  ldp x25, x26, [sp, #48]\n"
    "  ldp x27, x28, [sp, #64]\n  ldp x29, x30, [sp, #80]\n"
    "  ldp d8, d9, [sp, #96]\n  ldp d10, d11, [sp, #112]\n  ldp d12, d13, [sp, #128]\n  ldp d14, d15, [sp, #144]\n"
    "  add sp, sp, #160\n"
    "  ret\n");
/* words: 0-9 x19-x28, 10 frame pointer, 11 link register, 12-19 d8-d15 */
static void *first_frame(char *low, char *high, void (*entry)(void)) {
    (void)low;
    uint64_t *sp = (uint64_t *)((uintptr_t)high & ~(uintptr_t)15) - 20;
    memset(sp, 0, 20 * 8);
    sp[11] = (uintptr_t)entry;
    return sp;
}
#endif

#elif defined _WIN32
#include <windows.h>
#else
#include <ucontext.h>
#endif

/* AddressSanitizer keeps its own idea of where the stack is */
#if defined __SANITIZE_ADDRESS__
#define CORO_ASAN
#elif defined __has_feature
#if __has_feature(address_sanitizer)
#define CORO_ASAN
#endif
#endif
#ifdef CORO_ASAN
void __sanitizer_start_switch_fiber(void **fake_stack, const void *bottom, size_t size);
void __sanitizer_finish_switch_fiber(void *fake_stack, const void **old_bottom, size_t *old_size);
void __asan_unpoison_memory_region(void const volatile *at, size_t size);
#endif

enum { CANARY = 64 };                                 /* bytes at the end of the stack that must stay as they are */
struct Coro {
    char *stack;
    size_t size;
    void (*entry)(void);
#ifdef CORO_ASM
    void *sp;
#elif defined _WIN32
    LPVOID fiber;
#else
    ucontext_t context;
#endif
#ifdef CORO_ASAN
    void *fake;
#endif
};
static Coro *running;
#ifdef CORO_ASM
static void *main_sp;
#elif defined _WIN32
static LPVOID main_fiber;
#else
static ucontext_t main_context;
#endif
#ifdef CORO_ASAN
static const void *main_bottom;
static size_t main_size;
#endif

static void begin(void) {
#ifdef CORO_ASAN
    __sanitizer_finish_switch_fiber(NULL, &main_bottom, &main_size);
#endif
    running->entry();
    abort();
}
#if !defined CORO_ASM && defined _WIN32
static void WINAPI begin_fiber(LPVOID unused) { (void)unused; begin(); }
#endif

void coro_restart(Coro *c, void (*entry)(void)) {
    c->entry = entry;
#ifdef CORO_ASAN
    __asan_unpoison_memory_region(c->stack, c->size);
    c->fake = NULL;
#endif
    memset(c->stack, 0xA5, CANARY);
#ifdef CORO_ASM
    c->sp = first_frame(c->stack, c->stack + c->size, begin);
#elif defined _WIN32
    if (!main_fiber) main_fiber = IsThreadAFiber() ? GetCurrentFiber() : ConvertThreadToFiber(NULL);
    if (c->fiber) DeleteFiber(c->fiber);
    c->fiber = CreateFiber(c->size, begin_fiber, NULL);
    if (!c->fiber) abort();
#else
    getcontext(&c->context);
    c->context.uc_stack.ss_sp = c->stack;
    c->context.uc_stack.ss_size = c->size;
    c->context.uc_link = NULL;
    makecontext(&c->context, begin, 0);
#endif
}

Coro *coro_new(void (*entry)(void), size_t stack_size) {
    Coro *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->size = stack_size & ~(size_t)15;
    c->stack = malloc(c->size);
    if (!c->stack) { free(c); return NULL; }
    coro_restart(c, entry);
    return c;
}

void coro_enter(Coro *c) {
    running = c;
#ifdef CORO_ASAN
    void *fake;
    __sanitizer_start_switch_fiber(&fake, c->stack, c->size);
#endif
#ifdef CORO_ASM
    coro_swap(&main_sp, c->sp);
#elif defined _WIN32
    SwitchToFiber(c->fiber);
#else
    swapcontext(&main_context, &c->context);
#endif
#ifdef CORO_ASAN
    __sanitizer_finish_switch_fiber(fake, NULL, NULL);
#endif
}

void coro_leave(void) {
    Coro *c = running;
#ifdef CORO_ASAN
    __sanitizer_start_switch_fiber(&c->fake, main_bottom, main_size);
#endif
#ifdef CORO_ASM
    coro_swap(&c->sp, main_sp);
#elif defined _WIN32
    SwitchToFiber(main_fiber);
#else
    swapcontext(&c->context, &main_context);
#endif
#ifdef CORO_ASAN
    __sanitizer_finish_switch_fiber(c->fake, &main_bottom, &main_size);
#endif
}

bool coro_overflowed(const Coro *c) {
#if !defined CORO_ASM && defined _WIN32
    (void)c;                                          /* a fiber's stack is Windows' own and has a guard page */
#else
    for (int i = 0; i < CANARY; i++) if ((unsigned char)c->stack[i] != 0xA5) return true;
#endif
    return false;
}

const char *coro_kind(void) {
#ifdef CORO_ASM
    return CORO_ASM;
#elif defined _WIN32
    return "fibers";
#else
    return "ucontext";
#endif
}
