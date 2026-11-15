/* ============================================================
 * AgentOS syscalls — int 0x80, number in eax, args ebx/ecx/edx
 *
 * Every call from a ring3 agent passes through the capability gate.
 * User pointers are validated against the agent's own address space
 * before the kernel dereferences them; a bad pointer kills only the
 * calling agent (KILL_BAD_POINTER).
 * ============================================================ */
#include "syscall.h"
#include "audit.h"
#include "caps.h"
#include "console.h"
#include "memory.h"
#include "paging.h"
#include "sched.h"
#include "tool.h"

static int require_cap(uint32_t cap) {
    task_t *t = sched_current();
    if (!t)
        return 0;

    if (t->caps & cap)
        return 1;

    audit_log((int)t->pid, AUDIT_CAP_DENIED, cap, t->name);
    return 0;
}

static int tool_permitted(task_t *t, uint32_t tool_id) {
    if (!t || !(t->caps & CAP_TOOL))
        return 0;
    if (tool_id >= 32)
        return 0;
    return (t->tool_mask & (1u << tool_id)) != 0;
}

void syscall_handler(registers_t *r) {
    task_t *t = sched_current();

    switch (r->eax) {
        case SYS_WRITE:
            if (!require_cap(CAP_CONSOLE)) {
                r->eax = (uint32_t)-1;
                break;
            }
            if (t && t->user && !paging_user_str_ok((const char *)r->ebx, 4096)) {
                console_write("[syscall] bad user pointer from agent ");
                console_write(t->name);
                console_write("; killing it\n");
                sched_kill_current(AUDIT_KILL_BAD_POINTER, r->ebx);
            }
            console_write((const char *)r->ebx);
            r->eax = 0;
            break;

        case SYS_YIELD:
            r->eax = 0;
            schedule();
            break;

        case SYS_EXIT:
            sched_exit_current();
            break;

        case SYS_GETPID:
            r->eax = (uint32_t)sched_current_pid();
            break;

        case SYS_AGENT_STEP:
            r->eax = (uint32_t)agent_step();
            if (sched_current_killed()) {
                for (;;)
                    schedule();     /* budget exceeded: never resume */
            }
            break;

        case SYS_AGENT_AWAIT:
            if (!require_cap(CAP_TOOL)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)agent_await_tool(r->ebx);
            break;

        case SYS_TOOL_DONE:
            if (!require_cap(CAP_TOOL)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)agent_tool_done(r->ebx, (int32_t)r->ecx);
            break;

        case SYS_SLEEP:
            if (!require_cap(CAP_SLEEP)) {
                r->eax = (uint32_t)-1;
                break;
            }
            agent_sleep_ms(r->ebx);
            r->eax = 0;
            break;

        case SYS_AGENT_DUMP:
            if (!require_cap(CAP_ADMIN)) {
                r->eax = (uint32_t)-1;
                break;
            }
            agent_dump();
            r->eax = 0;
            break;

        case SYS_AUDIT_DUMP:
            if (!require_cap(CAP_ADMIN)) {
                r->eax = (uint32_t)-1;
                break;
            }
            audit_dump();
            r->eax = 0;
            break;

        case SYS_TOOL_CALL: {
            uint32_t tool_id = r->ebx;
            if (!tool_permitted(t, tool_id)) {
                audit_log(t ? (int)t->pid : -1, AUDIT_TOOL_DENIED, tool_id,
                          t ? t->name : "?");
                r->eax = (uint32_t)-1;
                break;
            }
            int result = tool_call(tool_id, r->ecx);
            audit_log((int)t->pid, AUDIT_TOOL_CALL, tool_id, t->name);
            r->eax = (uint32_t)result;
            break;
        }

        case SYS_MEM_ALLOC:
            if (!require_cap(CAP_MEMORY)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)agent_mem_alloc();
            break;

        case SYS_MEM_SAVE: {
            task_t *t = sched_current();
            if (!require_cap(CAP_MEMORY)) {
                r->eax = (uint32_t)-1;
                break;
            }
            uint32_t key = r->ebx;
            uint32_t v[MEM_DIM];
            v[0] = r->ecx;
            v[1] = r->edx;
            v[2] = r->esi;
            v[3] = r->ebp;
            r->eax = (uint32_t)mem_save((int)(t ? (int)t->pid : -1), key, v);
            break;
        }

        case SYS_MEM_QUERY: {
            task_t *t = sched_current();
            if (!require_cap(CAP_MEMORY)) {
                r->eax = (uint32_t)-1;
                break;
            }
            uint32_t q[MEM_DIM];
            q[0] = r->ecx;
            q[1] = r->edx;
            q[2] = r->esi;
            q[3] = r->ebp;
            uint32_t best_key = 0;
            uint32_t best_score = 0;
            uint32_t count = 0;
            mem_query((int)(t ? (int)t->pid : -1), q, &best_key, &best_score, &count);
            r->eax = count;
            r->ebx = best_key;
            r->ecx = best_score;
            break;
        }

        case SYS_AGENT_PAUSE:
            if (!require_cap(CAP_ADMIN)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)agent_pause((int)r->ebx);
            break;

        case SYS_AGENT_RESUME:
            if (!require_cap(CAP_ADMIN)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)agent_resume((int)r->ebx);
            break;

        case SYS_HEARTBEAT:
            if (!require_cap(CAP_HEARTBEAT)) {
                r->eax = (uint32_t)-1;
                break;
            }
            r->eax = (uint32_t)sched_heartbeat();
            break;

        case SYS_HALT:
            if (!require_cap(CAP_ADMIN)) {
                r->eax = (uint32_t)-1;
                break;
            }
            console_write("[syscall] halt requested; system stopped\n");
            for (;;)
                __asm__ volatile("cli; hlt");
            break;

        default:
            console_write("[syscall] unknown number ");
            console_write_dec(r->eax);
            console_write("\n");
            r->eax = (uint32_t)-1;
            break;
    }
}
