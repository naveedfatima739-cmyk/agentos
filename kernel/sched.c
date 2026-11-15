/* ============================================================
 * AgentOS agent scheduler — fixed priorities + round-robin.
 *
 * Context switch model:
 *   switch_context() pushes eflags, edi, esi, ebx, ebp, then
 *   saves esp into the outgoing task and loads the incoming esp.
 *   A new task's stack is pre-seeded with the same layout, with
 *   the final "return address" pointing at task_entry_trampoline.
 *
 * Milestone E adds:
 *   - agent lifecycle: CREATED / READY / RUNNING / PAUSED /
 *     AWAITING_TOOL / SLEEPING / DEAD / KILLED
 *   - fixed priorities (HIGH > NORMAL > LOW), RR within a level
 *   - per-agent step budget, CPU-tick budget, absolute deadline
 *   - tool await/wake and timed sleep
 *   - an audit trail of every lifecycle event and kill
 *
 * Milestone F adds:
 *   - ring3 agents with a private page directory + page table
 *   - CR3 and TSS esp0 switching on every context switch
 *   - per-agent capability bits, tool namespaces and heap quotas
 *   - slot reaping that returns physical frames to the pool
 *   - fault kills that only terminate the offending agent
 *
 * v1.2: the static task table is gone; tasks are heap-allocated nodes
 * in a circular list and kernel stacks come from the frame pool, so the
 * number of supervised agents is bounded only by memory.
 * ============================================================ */
#include "sched.h"
#include "audit.h"
#include "caps.h"
#include "console.h"
#include "frame.h"
#include "gdt.h"
#include "io.h"
#include "memory.h"
#include "paging.h"
#include "timer.h"

#define SCHED_QUANTUM_TICKS 5   /* 50 ms at 100 Hz */
#define AGING_TICKS         50  /* 500 ms waiting promotes one level (cap HIGH) */

/* Circular list of task_t nodes, allocated from the frame pool. */
static task_t  *task_ring;
static task_t  *task_tail;      /* last node (keeps insert O(1)) */
static task_t  *rr_cursor;      /* round-robin fair-share cursor */

static task_t *current;
static task_t *idle;
static task_t  boot_task;       /* represents the kernel_main context */
static uint32_t next_pid;   /* zero-init: .data stays empty (hash region immutable) */

extern void switch_context(uint32_t *old_esp, uint32_t new_esp);
extern void task_entry_trampoline(void);
extern void user_enter(uint32_t entry, uint32_t stack, uint32_t arg);
extern uint8_t user_blob_start[];
extern uint8_t user_blob_end[];

/* ---- tiny helpers (no libc) ---- */
static void memzero(void *p, uint32_t n) {
    uint8_t *b = (uint8_t *)p;
    while (n--) *b++ = 0;
}

static void name_copy(char *dst, const char *src) {
    int i = 0;
    while (src[i] && i < TASK_NAME_LEN - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static uint32_t ms_to_ticks(uint32_t ms) {
    uint32_t hz = timer_hz();
    uint32_t t = (ms * hz + 999u) / 1000u;
    if (t == 0 && ms != 0)
        t = 1;
    return t;
}

static int runnable(const task_t *t) {
    return t->state == TASK_READY || t->state == TASK_CREATED;
}

/* The running task may be re-selected; a sleeping/awaiting/dead task may not. */
static int selectable(const task_t *t) {
    return runnable(t) || (t == current && t->state == TASK_RUNNING);
}

/* Seed a fresh kernel stack for a new task. The layout must match
 * switch_context's pops: eflags, edi, esi, ebx, ebp, return address. */
static uint32_t seed_stack(uint32_t top) {
    uint32_t *sp = (uint32_t *)(top & ~0xFu);

    *--sp = (uint32_t)task_entry_trampoline;   /* ret target (high) */
    *--sp = 0;                                 /* ebp */
    *--sp = 0;                                 /* ebx */
    *--sp = 0;                                 /* esi */
    *--sp = 0;                                 /* edi */
    *--sp = 0x00000202u;                       /* eflags: IF=1, bit1 (low) */
    return (uint32_t)sp;
}

/* ---- circular list helpers (head = newest, tail = oldest) ---- */
static void list_add(task_t *t) {
    if (!task_ring) {
        t->next = t;
        task_ring = t;
        task_tail = t;
        return;
    }
    t->next = task_ring;        /* t becomes the new head */
    task_tail->next = t;        /* oldest node points at the new head */
    task_ring = t;              /* tail unchanged: still the oldest node */
}

static uint32_t count_tasks(void) {
    uint32_t n = 0;
    if (!task_ring)
        return 0;
    task_t *t = task_ring;
    do {
        n++;
        t = t->next;
    } while (t != task_ring);
    return n;
}

/* Remove t (a node in the ring). */
static void list_remove(task_t *t) {
    if (!task_ring)
        return;

    task_t *p = task_ring, *prev = 0;
    do {
        if (p == t) {
            if (p->next == p) {             /* single node */
                task_ring = 0;
                task_tail = 0;
            } else if (p == task_ring) {
                task_tail->next = p->next;  /* old tail points past head */
                task_ring = p->next;
            } else {
                prev->next = p->next;
                if (t == task_tail)
                    task_tail = prev;       /* removed the tail: new tail */
            }
            p->next = 0;
            return;
        }
        prev = p;
        p = p->next;
    } while (p != task_ring);
}

static task_t *task_alloc(void) {
    task_t *t = (task_t *)frame_alloc();   /* task_t fits in a frame */
    if (!t)
        return 0;
    memzero(t, sizeof(*t));
    return t;
}

static uint32_t stack_alloc(task_t *t) {
    uint32_t base = frame_alloc_contiguous(TASK_STACK_SIZE / FRAME_SIZE);
    if (!base)
        return 0;
    t->stack_base = base;
    return base;
}

/* Free every frame owned by t, then the task node itself. */
static void task_destroy(task_t *t) {
    for (uint32_t i = 0; i < t->user_frame_count; i++)
        frame_free(t->user_frames[i]);

    uint32_t base = t->stack_base;
    if (base)
        for (uint32_t i = 0; i < TASK_STACK_SIZE / FRAME_SIZE; i++)
            frame_free(base + i * FRAME_SIZE);

    frame_free((uint32_t)t);
}

/* ---- idle task ---- */
static void idle_main(void) {
    for (;;)
        __asm__ volatile("hlt");
}

/* ---- task creation ---- */
static task_t *create_task(const agent_spec_t *spec) {
    task_t *t = task_alloc();
    if (!t)
        return 0;

    uint32_t base = stack_alloc(t);
    if (!base) {
        frame_free((uint32_t)t);
        return 0;
    }

    name_copy(t->name, spec->name);
    t->pid              = next_pid++;
    t->entry            = spec->entry;
    t->priority         = spec->priority;
    t->step_budget      = spec->step_budget;
    t->cpu_budget_ticks = spec->cpu_budget_ticks;
    t->state            = TASK_CREATED;

    t->cr3              = paging_kernel_pd_phys();
    t->caps             = CAP_ALL;
    t->tool_mask        = 0xFFFFFFFFu;
    t->user             = 0;

    if (spec->deadline_ms)
        t->deadline_tick = timer_ticks() + ms_to_ticks(spec->deadline_ms);

    t->kernel_stack_top = (base + TASK_STACK_SIZE) & ~0xFu;
    t->esp              = seed_stack(t->kernel_stack_top);

    list_add(t);

    audit_log((int)t->pid, AUDIT_AGENT_CREATED, (uint32_t)t->priority, t->name);
    return t;
}

/* ---- ring3 agent creation ---- */
static uint32_t alloc_user_frame(task_t *t) {
    if (t->user_frame_count >= MAX_USER_FRAMES)
        return 0;

    uint32_t f = frame_alloc();
    if (!f)
        return 0;

    t->user_frames[t->user_frame_count++] = f;
    return f;
}

static void user_task_entry(void);

int task_create_user(const char *name, uint32_t role,
                     task_priority_t priority, uint32_t caps,
                     uint32_t tool_mask, uint32_t mem_page_quota) {
    if (!name)
        return -1;

    task_t *t = task_alloc();
    if (!t)
        return -1;

    uint32_t base = stack_alloc(t);
    if (!base) {
        task_destroy(t);
        return -1;
    }

    name_copy(t->name, name);
    t->pid              = next_pid++;
    t->entry            = user_task_entry;
    t->priority         = priority;
    t->state            = TASK_CREATED;
    t->user             = 1;
    t->user_role        = role;
    t->caps             = caps;
    t->tool_mask        = tool_mask;
    t->mem_page_quota   = mem_page_quota;
    t->heap_next        = USER_HEAP_VA;

    t->kernel_stack_top = (base + TASK_STACK_SIZE) & ~0xFu;
    t->esp              = seed_stack(t->kernel_stack_top);

    /* Page directory + one page table per user window (PDE 256..259). */
    uint32_t pd = alloc_user_frame(t);
    uint32_t pts[USER_WINDOW_COUNT];
    int ok = 1;
    if (!pd)
        ok = 0;
    for (uint32_t w = 0; w < USER_WINDOW_COUNT; w++) {
        pts[w] = alloc_user_frame(t);
        if (!pts[w])
            ok = 0;
    }
    if (!ok) {
        task_destroy(t);
        return -1;
    }

    uint32_t *pts_v[USER_WINDOW_COUNT];
    for (uint32_t w = 0; w < USER_WINDOW_COUNT; w++) {
        t->user_pt[w] = (uint32_t *)pts[w];
        pts_v[w] = (uint32_t *)pts[w];
    }
    t->user_pd = pd;
    t->cr3     = pd;
    paging_build_user_pd((uint32_t *)pd, pts_v, USER_WINDOW_COUNT);

    /* Code / data / two stack pages. */
    uint32_t code = alloc_user_frame(t);
    uint32_t data = alloc_user_frame(t);
    uint32_t stk1 = alloc_user_frame(t);
    uint32_t stk2 = alloc_user_frame(t);
    if (!code || !data || !stk1 || !stk2) {
        task_destroy(t);
        return -1;
    }

    memzero((void *)code, FRAME_SIZE);
    memzero((void *)data, FRAME_SIZE);
    memzero((void *)stk1, FRAME_SIZE);
    memzero((void *)stk2, FRAME_SIZE);

    uint32_t blob = (uint32_t)(user_blob_end - user_blob_start);
    if (blob > FRAME_SIZE) {
        task_destroy(t);
        return -1;
    }

    uint8_t *dst = (uint8_t *)code;
    uint8_t *src = user_blob_start;
    for (uint32_t b = 0; b < blob; b++)
        dst[b] = src[b];

    paging_user_map(t->user_pt[0], USER_CODE_VA, code, PAGE_USER);
    paging_user_map(t->user_pt[0], USER_DATA_VA, data, PAGE_USER | PAGE_RW);
    paging_user_map(t->user_pt[0], USER_STACK_BOTTOM, stk1, PAGE_USER | PAGE_RW);
    paging_user_map(t->user_pt[0], USER_STACK_BOTTOM + FRAME_SIZE, stk2,
                    PAGE_USER | PAGE_RW);

    list_add(t);

    audit_log((int)t->pid, AUDIT_AGENT_CREATED, role, t->name);
    return (int)t->pid;
}

int task_create(const char *name, void (*entry)(void)) {
    agent_spec_t spec = { name, entry, PRIO_NORMAL, 0, 0, 0 };
    task_t *t = create_task(&spec);
    return t ? (int)t->pid : -1;
}

int task_create_agent(const agent_spec_t *spec) {
    if (!spec || !spec->name || !spec->entry)
        return -1;
    task_t *t = create_task(spec);
    return t ? (int)t->pid : -1;
}

void sched_init(void) {
    task_ring = 0;
    task_tail = 0;
    rr_cursor = 0;
    current   = 0;
    next_pid  = 1;

    audit_init();

    agent_spec_t idle_spec = { "idle", idle_main, PRIO_LOW, 0, 0, 0 };
    idle = create_task(&idle_spec);
}

/* Round-robin at the highest *effective* priority (aging, capped at HIGH). */
static uint32_t eff_prio(const task_t *t) {
    uint32_t eff = (uint32_t)t->priority + t->wait_ticks / AGING_TICKS;
    if (eff > PRIO_HIGH)
        eff = PRIO_HIGH;
    return eff;
}

static task_t *pick_next(void) {
    uint32_t best = 0;
    int found = 0;

    /* find the highest effective priority among selectable tasks */
    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if (t != idle && selectable(t)) {
            uint32_t e = eff_prio(t);
            if (!found || e > best) {
                best = e;
                found = 1;
            }
        }
        if (n == task_ring)
            break;
        t = n;
    }

    /* round-robin within that level, starting after the cursor */
    if (found) {
        if (!rr_cursor)
            rr_cursor = task_ring;

        task_t *start = rr_cursor->next;
        for (task_t *t = start; ; t = t->next) {
            if (t != idle && selectable(t) && eff_prio(t) == best) {
                rr_cursor = t;
                return t;
            }
            if (t->next == start)
                break;
        }
    }

    if (idle && selectable(idle))
        return idle;
    return current;
}

void schedule(void) {
    if (!current) return;

    task_t *prev = current;
    task_t *next = pick_next();
    if (!next || next == prev) return;

    if (prev->state == TASK_RUNNING)
        prev->state = TASK_READY;

    if (next->state == TASK_CREATED) {
        next->started = 1;
        audit_log((int)next->pid, AUDIT_AGENT_STARTED, (uint32_t)next->priority, next->name);
    }

    next->state = TASK_RUNNING;
    next->switches++;

    /* The kernel is mapped in every address space, so it is safe to
     * change CR3 before touching the incoming task's stack. */
    paging_switch(next->cr3);
    tss_set_esp0(next->kernel_stack_top);

    current = next;
    switch_context(&prev->esp, next->esp);
}

void sched_start(void) {
    memzero(&boot_task, sizeof(boot_task));
    name_copy(boot_task.name, "kmain");
    boot_task.pid               = 0;
    boot_task.state             = TASK_DEAD;   /* bootstrap context is never picked */
    boot_task.cr3               = paging_kernel_pd_phys();
    boot_task.caps              = CAP_ALL;
    boot_task.tool_mask         = 0xFFFFFFFFu;
    boot_task.kernel_stack_top  = 0;

    current = &boot_task;
    schedule();

    /* Only reached if no task is runnable. */
    for (;;)
        __asm__ volatile("hlt");
}

/* Mark a task dead by policy. Must be called with interrupts masked
 * (IRQ tick or syscall gate context). */
static void kill_task(task_t *t, audit_event_t ev, uint32_t arg) {
    if (!t) return;
    if (t->state == TASK_UNUSED || t->state == TASK_DEAD || t->state == TASK_KILLED)
        return;

    t->kill_reason = (uint32_t)ev;
    t->state = TASK_KILLED;
    audit_log((int)t->pid, ev, arg, t->name);
}

/* Kill the current agent at the point of detection. The caller's kernel
 * stack is abandoned; the task can never be selected again. */
void sched_kill_current(uint32_t ev, uint32_t arg) {
    task_t *t = current;

    if (t && t->state != TASK_DEAD && t->state != TASK_KILLED) {
        t->kill_reason = ev;
        t->state       = TASK_KILLED;
        audit_log((int)t->pid, (audit_event_t)ev, arg, t->name);
    }

    for (;;)
        schedule();
}

void sched_reap(void) {
    uint32_t flags = irq_save();

    /* Sweep the ring; each victim is removed before moving on. */
    for (;;) {
        task_t *victim = 0;
        if (task_ring) {
            task_t *t = task_ring;
            do {
                if (t != current && t != idle &&
                    (t->state == TASK_DEAD || t->state == TASK_KILLED)) {
                    victim = t;
                    break;
                }
                t = t->next;
            } while (t != task_ring);
        }
        if (!victim)
            break;

        if (victim == rr_cursor)
            rr_cursor = 0;

        list_remove(victim);
        task_destroy(victim);
    }

    irq_restore(flags);
}

task_t *sched_find_pid(int pid) {
    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if ((int)t->pid == pid)
            return t;
        if (n == task_ring)
            break;
        t = n;
    }
    return 0;
}

int sched_set_heartbeat(int pid, uint32_t ms) {
    uint32_t flags = irq_save();
    task_t *t = sched_find_pid(pid);

    if (!t) {
        irq_restore(flags);
        return -1;
    }

    if (ms == 0) {
        t->heartbeat_interval = 0;
        t->heartbeat_deadline = 0;
    } else {
        uint32_t ticks = ms_to_ticks(ms);
        if (ticks == 0)
            ticks = 1;
        t->heartbeat_interval = ticks;
        t->heartbeat_deadline = timer_ticks() + ticks;
    }

    irq_restore(flags);
    return 0;
}

int sched_heartbeat(void) {
    task_t *t = current;
    if (!t || t->state != TASK_RUNNING || t->heartbeat_interval == 0)
        return -1;

    t->heartbeat_deadline = timer_ticks() + t->heartbeat_interval;
    return 0;
}

int agent_kill_pid(int pid, uint32_t ev, uint32_t arg) {
    uint32_t flags = irq_save();
    task_t *t = sched_find_pid(pid);

    if (!t || t == current || t->state == TASK_UNUSED ||
        t->state == TASK_DEAD || t->state == TASK_KILLED) {
        irq_restore(flags);
        return -1;
    }

    kill_task(t, (audit_event_t)ev, arg);
    irq_restore(flags);
    return 0;
}

int agent_pause(int pid) {
    uint32_t flags = irq_save();
    task_t *t = sched_find_pid(pid);

    if (!t || t == current || t->state == TASK_UNUSED ||
        t->state == TASK_DEAD || t->state == TASK_KILLED) {
        irq_restore(flags);
        return -1;
    }

    if (t->state == TASK_PAUSED) {
        irq_restore(flags);
        return 0;              /* idempotent */
    }

    t->state = TASK_PAUSED;
    audit_log((int)t->pid, AUDIT_AGENT_PAUSE, 0, t->name);
    irq_restore(flags);
    return 0;
}

int agent_resume(int pid) {
    uint32_t flags = irq_save();
    task_t *t = sched_find_pid(pid);

    if (!t || t->state != TASK_PAUSED) {
        irq_restore(flags);
        return -1;
    }

    t->state = TASK_READY;
    audit_log((int)t->pid, AUDIT_AGENT_RESUME, 0, t->name);
    irq_restore(flags);
    return 0;
}

int agent_set_priority(int pid, int prio) {
    uint32_t flags = irq_save();
    task_t *t = sched_find_pid(pid);

    if (!t || t == current || t->state == TASK_UNUSED ||
        t->state == TASK_DEAD || t->state == TASK_KILLED) {
        irq_restore(flags);
        return -1;
    }
    if (prio != PRIO_LOW && prio != PRIO_NORMAL && prio != PRIO_HIGH) {
        irq_restore(flags);
        return -1;
    }

    t->priority = (task_priority_t)prio;
    t->wait_ticks = 0;   /* fresh aging slate */
    audit_log((int)t->pid, AUDIT_AGENT_PRIO, (uint32_t)prio, t->name);
    irq_restore(flags);
    return 0;
}

void sched_tick(void) {
    uint32_t now = timer_ticks();

    /* Aging: every task accrues waiting time; effective priority is capped
     * at HIGH so aged LOW/NORMAL tasks can compete with HIGH. */
    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if (t->state != TASK_UNUSED)
            t->wait_ticks++;
        if (n == task_ring)
            break;
        t = n;
    }

    /* Wake sleepers and enforce deadlines even for non-running agents. */
    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if (t->state == TASK_UNUSED)
            goto next;

        if (t->state == TASK_SLEEPING &&
            (int32_t)(now - t->wake_tick) >= 0) {
            t->state = TASK_READY;
            audit_log((int)t->pid, AUDIT_AGENT_SLEEP_WAKE, now, t->name);
        }

        if (t->deadline_tick &&
            (int32_t)(now - t->deadline_tick) >= 0 &&
            t->state != TASK_DEAD && t->state != TASK_KILLED) {
            kill_task(t, AUDIT_KILL_TIMEOUT, t->deadline_tick);
        }

        /* Watchdog: a component that stops heartbeating is contained
         * even if it is merely blocked in a long sleep. */
        if (t->heartbeat_interval && t->heartbeat_deadline &&
            (int32_t)(now - t->heartbeat_deadline) >= 0 &&
            t->state != TASK_DEAD && t->state != TASK_KILLED) {
            kill_task(t, AUDIT_KILL_WATCHDOG, t->heartbeat_deadline);
        }

next:
        if (n == task_ring)
            break;
        t = n;
    }

    if (!current)
        return;

    if (current->state == TASK_RUNNING) {
        current->ticks++;

        if (current->cpu_budget_ticks &&
            current->ticks >= current->cpu_budget_ticks) {
            kill_task(current, AUDIT_KILL_CPU_BUDGET, current->ticks);
        } else if (current->step_budget &&
                   current->steps_used > current->step_budget) {
            kill_task(current, AUDIT_KILL_STEP_BUDGET, current->steps_used);
        }
    }

    if ((now % SCHED_QUANTUM_TICKS) == 0 || current->state != TASK_RUNNING)
        schedule();
}

void sched_exit_current(void) {
    task_t *t = current;
    if (t && t->state != TASK_DEAD && t->state != TASK_KILLED) {
        t->state = TASK_DEAD;
        audit_log((int)t->pid, AUDIT_AGENT_EXIT, t->steps_used, t->name);
    }
    for (;;)
        schedule();     /* a dead task must never continue */
}

int sched_current_pid(void) {
    return current ? (int)current->pid : -1;
}

task_t *sched_current(void) {
    return current;
}

int sched_current_killed(void) {
    return current && current->state == TASK_KILLED;
}

/* Number of live tasks (for diagnostics). */
uint32_t sched_task_count(void) {
    return count_tasks();
}

/* ============================================================
 * Agent supervision API
 * ============================================================ */

int agent_step(void) {
    task_t *t = current;
    if (!t || t->state != TASK_RUNNING)
        return -1;

    t->steps_used++;

    if (t->step_budget && t->steps_used > t->step_budget) {
        kill_task(t, AUDIT_KILL_STEP_BUDGET, t->steps_used);
        return -1;
    }

    /* Milestone H phase 6: inject the agent's memory context on every step. */
    uint32_t ctx[MEM_DIM];
    uint32_t ctx_score = 0;
    uint32_t ctx_count = 0;
    mem_context((int)t->pid, ctx, &ctx_score, &ctx_count);
    for (uint32_t d = 0; d < MEM_DIM; d++)
        t->mem_ctx[d] = ctx[d];
    t->mem_ctx_score = ctx_score;
    t->mem_ctx_count = ctx_count;

    return (int)t->steps_used;
}

int agent_await_tool(uint32_t tool_id) {
    task_t *t = current;
    if (!t || t->state != TASK_RUNNING)
        return -1;

    t->awaiting_tool = tool_id;
    t->tool_result   = 0;
    t->state         = TASK_AWAITING_TOOL;
    audit_log((int)t->pid, AUDIT_AGENT_AWAIT, tool_id, t->name);

    while (t->state == TASK_AWAITING_TOOL)
        schedule();

    if (t->state == TASK_KILLED) {
        for (;;)
            schedule();     /* timed out while waiting; never resume */
    }

    t->awaiting_tool = 0;
    return (int)t->tool_result;
}

int agent_tool_done(uint32_t tool_id, int32_t result) {
    int woke = 0;
    uint32_t flags = irq_save();

    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if (t->state == TASK_AWAITING_TOOL && t->awaiting_tool == tool_id) {
            t->tool_result = result;
            t->state       = TASK_READY;
            audit_log((int)t->pid, AUDIT_AGENT_WAKE, tool_id, t->name);
            woke++;
        }
        if (n == task_ring)
            break;
        t = n;
    }

    irq_restore(flags);
    return woke;
}

void agent_sleep_ms(uint32_t ms) {
    task_t *t = current;
    if (!t || t->state != TASK_RUNNING)
        return;

    uint32_t delta = ms_to_ticks(ms);
    if (delta == 0)
        delta = 1;

    t->wake_tick = timer_ticks() + delta;
    t->state     = TASK_SLEEPING;
    audit_log((int)t->pid, AUDIT_AGENT_SLEEP, ms, t->name);

    while (t->state == TASK_SLEEPING)
        schedule();

    if (t->state == TASK_KILLED) {
        for (;;)
            schedule();     /* killed while sleeping; never resume */
    }
}

int agent_mem_alloc(void) {
    task_t *t = current;
    if (!t || !t->user || t->state != TASK_RUNNING)
        return -1;

    if (t->mem_pages_used >= t->mem_page_quota ||
        t->user_frame_count >= MAX_USER_FRAMES) {
        audit_log((int)t->pid, AUDIT_MEM_DENIED, t->mem_pages_used, t->name);
        return -1;
    }

    /* Overflow: when the first window's heap is exhausted, promote
     * heap_next into the second window (0x40400000). */
    if (t->heap_next >= USER_HEAP_LIMIT && t->heap_next < USER_BASE_2)
        t->heap_next = USER_BASE_2;

    uint32_t va = t->heap_next;
    if (va + FRAME_SIZE > USER_LIMIT_4) {
        audit_log((int)t->pid, AUDIT_MEM_DENIED, t->mem_pages_used, t->name);
        return -1;
    }

    uint32_t window = (va - USER_BASE) / USER_WINDOW_STRIDE;
    if (window >= USER_WINDOW_COUNT || !t->user_pt[window]) {
        audit_log((int)t->pid, AUDIT_MEM_DENIED, t->mem_pages_used, t->name);
        return -1;
    }
    uint32_t *pt = t->user_pt[window];

    uint32_t f = alloc_user_frame(t);
    if (!f) {
        audit_log((int)t->pid, AUDIT_MEM_DENIED, t->mem_pages_used, t->name);
        return -1;
    }

    memzero((void *)f, FRAME_SIZE);
    paging_user_map(pt, va, f, PAGE_USER | PAGE_RW);

    t->heap_next       += FRAME_SIZE;
    t->mem_pages_used  += 1;

    audit_log((int)t->pid, AUDIT_MEM_ALLOC, va, t->name);
    return (int)va;
}

/* ============================================================
 * Ring3 entry
 * ============================================================ */

static void user_task_entry(void) {
    task_t *t = current;
    if (!t)
        return;

    tss_set_esp0(t->kernel_stack_top);
    user_enter(USER_CODE_VA, USER_STACK_TOP, t->user_role);

    for (;;)
        schedule();
}

/* ============================================================
 * Introspection
 * ============================================================ */

const char *task_state_name(task_state_t s) {
    switch (s) {
        case TASK_UNUSED:        return "UNUSED";
        case TASK_CREATED:       return "CREATED";
        case TASK_READY:         return "READY";
        case TASK_RUNNING:       return "RUNNING";
        case TASK_PAUSED:        return "PAUSED";
        case TASK_AWAITING_TOOL: return "AWAIT_TOOL";
        case TASK_SLEEPING:      return "SLEEPING";
        case TASK_DEAD:          return "DEAD";
        case TASK_KILLED:        return "KILLED";
        default:                 return "?";
    }
}

const char *task_priority_name(task_priority_t p) {
    switch (p) {
        case PRIO_LOW:    return "LOW";
        case PRIO_NORMAL: return "NORMAL";
        case PRIO_HIGH:   return "HIGH";
        default:          return "?";
    }
}

static void write_padded(const char *s, uint32_t width) {
    uint32_t n = 0;
    while (s[n] && n < width) {
        console_putc(s[n]);
        n++;
    }
    while (n < width) {
        console_putc(' ');
        n++;
    }
}

void agent_dump(void) {
    uint32_t flags = irq_save();

    console_write("\n[agents] pid name             state        prio    steps   cpu      sw  note\n");
    for (task_t *t = task_ring; t; ) {
        task_t *n = t->next;
        if (t->state != TASK_UNUSED) {
            console_write("[agents] ");
            console_write_dec(t->pid);
            console_write("   ");
            write_padded(t->name, TASK_NAME_LEN);
            write_padded(task_state_name(t->state), 12);
            write_padded(task_priority_name(t->priority), 7);
            console_write_dec(t->steps_used);
            console_write("/");
            if (t->step_budget) console_write_dec(t->step_budget);
            else                console_write("inf");
            console_write("   ");
            console_write_dec(t->ticks);
            console_write("/");
            if (t->cpu_budget_ticks) console_write_dec(t->cpu_budget_ticks);
            else                     console_write("inf");
            console_write("   ");
            console_write_dec(t->switches);
            console_write("  ");

            if (t->kill_reason)
                console_write(audit_event_name(t->kill_reason));
            else if (t->state == TASK_AWAITING_TOOL) {
                console_write("tool=");
                console_write_dec(t->awaiting_tool);
            } else if (t->state == TASK_SLEEPING) {
                console_write("wake=");
                console_write_dec(t->wake_tick);
            } else if (t->user) {
                console_write("ring3 role=");
                console_write_dec(t->user_role);
                if (t->mem_page_quota) {
                    console_write(" mem=");
                    console_write_dec(t->mem_pages_used);
                    console_write("/");
                    console_write_dec(t->mem_page_quota);
                }
            }
            console_write("\n");
        }
        if (n == task_ring)
            break;
        t = n;
    }
    console_write("\n");

    irq_restore(flags);
}

void task_start_current(void) {
    task_t *t = current;
    if (!t || !t->entry) return;

    t->entry();            /* run the task body (user tasks never return) */

    if (t->state != TASK_KILLED) {
        t->state = TASK_DEAD;
        audit_log((int)t->pid, AUDIT_AGENT_EXIT, t->steps_used, t->name);
    }
    for (;;)
        schedule();        /* never resumed */
}
