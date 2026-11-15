#ifndef AGENTOS_SYSCALL_H
#define AGENTOS_SYSCALL_H

#include <stdint.h>
#include "idt.h"

/* Syscall numbers (passed in eax). */
#define SYS_WRITE       1
#define SYS_YIELD       2
#define SYS_EXIT        3
#define SYS_GETPID      4
#define SYS_AGENT_STEP  5
#define SYS_AGENT_AWAIT 6
#define SYS_TOOL_DONE   7
#define SYS_SLEEP       8
#define SYS_AGENT_DUMP  9
#define SYS_AUDIT_DUMP  10
#define SYS_HALT        11
#define SYS_TOOL_CALL   12
#define SYS_MEM_ALLOC   13
#define SYS_HEARTBEAT   14
#define SYS_MEM_SAVE    15
#define SYS_MEM_QUERY   16
#define SYS_AGENT_PAUSE 17
#define SYS_AGENT_RESUME 18

/* int 0x80 handler (called from the ISR dispatcher). */
void syscall_handler(registers_t *r);

/* ---- user-side wrappers (freestanding) ---- */
static inline int sys_write(const char *s) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_WRITE), "b"(s)
                     : "memory");
    return ret;
}

static inline int sys_yield(void) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_YIELD)
                     : "memory");
    return ret;
}

static inline int sys_getpid(void) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_GETPID)
                     : "memory");
    return ret;
}

static inline void sys_exit(void) {
    __asm__ volatile("int $0x80"
                     :
                     : "a"(SYS_EXIT)
                     : "memory");
}

/* ---- agent supervision wrappers ---- */

static inline int sys_agent_step(void) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_AGENT_STEP)
                     : "memory");
    return ret;
}

static inline int sys_agent_await(uint32_t tool_id) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_AGENT_AWAIT), "b"(tool_id)
                     : "memory");
    return ret;
}

static inline int sys_tool_done(uint32_t tool_id, int32_t result) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_TOOL_DONE), "b"(tool_id), "c"(result)
                     : "memory");
    return ret;
}

static inline void sys_sleep(uint32_t ms) {
    __asm__ volatile("int $0x80"
                     :
                     : "a"(SYS_SLEEP), "b"(ms)
                     : "memory");
}

static inline void sys_agent_dump(void) {
    __asm__ volatile("int $0x80"
                     :
                     : "a"(SYS_AGENT_DUMP)
                     : "memory");
}

static inline void sys_audit_dump(void) {
    __asm__ volatile("int $0x80"
                     :
                     : "a"(SYS_AUDIT_DUMP)
                     : "memory");
}

static inline void sys_halt(void) {
    __asm__ volatile("int $0x80"
                     :
                     : "a"(SYS_HALT)
                     : "memory");
    for (;;)
        __asm__ volatile("cli; hlt");
}

static inline int sys_tool_call(uint32_t tool_id, uint32_t arg) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_TOOL_CALL), "b"(tool_id), "c"(arg)
                     : "memory");
    return ret;
}

static inline int sys_mem_alloc(void) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_MEM_ALLOC)
                     : "memory");
    return ret;
}

static inline int sys_heartbeat(void) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_HEARTBEAT)
                     : "memory");
    return ret;
}

static inline int sys_mem_save(uint32_t key, uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3) {
    register uint32_t rv2 asm("esi") = v2;
    register uint32_t rv3 asm("ebp") = v3;
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_MEM_SAVE), "b"(key), "c"(v0), "d"(v1), "r"(rv2), "r"(rv3)
                     : "memory");
    return ret;
}

static inline int sys_mem_query(uint32_t key, uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3) {
    register uint32_t rv2 asm("esi") = v2;
    register uint32_t rv3 asm("ebp") = v3;
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_MEM_QUERY), "b"(key), "c"(v0), "d"(v1), "r"(rv2), "r"(rv3)
                     : "memory");
    return ret;
}

static inline int sys_agent_pause(int pid) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_AGENT_PAUSE), "b"((uint32_t)pid)
                     : "memory");
    return ret;
}

static inline int sys_agent_resume(int pid) {
    int ret;
    __asm__ volatile("int $0x80"
                     : "=a"(ret)
                     : "a"(SYS_AGENT_RESUME), "b"((uint32_t)pid)
                     : "memory");
    return ret;
}

#endif
