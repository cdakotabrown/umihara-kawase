/* Two stacks for one thread: the game's task (c/kernel.c, main_task) waits for a frame from any depth of calls, so it needs a stack of
 * its own. A few instructions of assembly on x86-64 (System V and Windows) and ARM64 (Linux, macOS); elsewhere fibers on Windows and
 * ucontext on the rest (-DCORO_PORTABLE asks for those everywhere). Only the main program and one coroutine at a time: coroutines do
 * not start each other. */
#ifndef CORO_H
#define CORO_H
#include <stdbool.h>
#include <stddef.h>

typedef struct Coro Coro;
Coro *coro_new(void (*entry)(void), size_t stack_size);   /* NULL: no memory. It runs at the first coro_enter; entry must never return */
void coro_restart(Coro *c, void (*entry)(void));          /* forget where it was and begin at entry again */
void coro_enter(Coro *c);                                 /* from the main program: run c until it calls coro_leave */
void coro_leave(void);                                    /* from the coroutine: back to where coro_enter was called */
bool coro_overflowed(const Coro *c);                      /* it has used its stack up to the end: nothing can be trusted any more */
const char *coro_kind(void);
#endif
