#ifndef AGENTOS_SCHED_H
#define AGENTOS_SCHED_H

#include <stdint.h>
#include "paging.h"

#define TASK_NAME_LEN      16
#define TASK_STACK_SIZE    16384   /* 16 KiB per task (frame-pool allocated) */
#define MAX_USER_FRAMES    264

/* Agent lifecycle. CREATED exists between task_create_agent() and the
 * first time the task is scheduled; it is runnable like READY. */
typedef enum {
    TASK_UNUSED = 0,
    TASK_CREATED,
    TASK_READY,
    TASK_RUNNING,
    TASK_PAUSED,
    TASK_AWAITING_TOOL,
    TASK_SLEEPING,
    TASK_DEAD,
    TASK_KILLED
} task_state_t;

/* Fixed priorities; round-robin within each level. */
typedef enum {
    PRIO_LOW = 0,
    PRIO_NORMAL,
    PRIO_HIGH
} task_priority_t;

typedef struct task {
    uint32_t        esp;          /* saved stack pointer (context) */
    uint32_t        pid;
    task_state_t    state;
    task_priority_t priority;
    char            name[TASK_NAME_LEN];
    void          (*entry)(void);
    struct task    *next;         /* circular list link */
    uint32_t        stack_base;   /* kernel stack physical/VA base (4 frames) */

    uint32_t        ticks;        /* CPU ticks consumed */
    uint32_t        switches;     /* times scheduled in */
    uint32_t        started;      /* first run seen */

    uint32_t        steps_used;   /* agent step() calls */
    uint32_t        step_budget;  /* 0 = unlimited */

    uint32_t        cpu_budget_ticks; /* 0 = unlimited */
    uint32_t        deadline_tick;    /* absolute tick, 0 = none */
    uint32_t        wake_tick;        /* sleep wake-up tick */
    uint32_t        heartbeat_interval; /* ticks, 0 = watchdog disabled */
    uint32_t        heartbeat_deadline; /* absolute tick */

    uint32_t        awaiting_tool;    /* tool id while AWAITING_TOOL */
    int32_t         tool_result;      /* value returned from await */

    uint32_t        kill_reason;      /* audit event that killed it */

    /* ---- isolation (Milestone F) ---- */
    uint32_t        cr3;              /* page directory active for this task */
    uint32_t        kernel_stack_top; /* TSS esp0 for ring3 traps */
    uint32_t        caps;             /* capability bits (caps.h) */
    uint32_t        tool_mask;        /* per-agent tool namespace */
    uint32_t        user;             /* 1 = ring3 agent */
    uint32_t        user_role;        /* argument passed to the user image */
    uint32_t        mem_pages_used;   /* heap pages allocated */
    uint32_t        mem_page_quota;   /* 0 = no heap */
    uint32_t        mem_ctx[4];        /* injected memory context (Milestone H) */
    uint32_t        mem_ctx_score;
    uint32_t        mem_ctx_count;
    uint32_t        heap_next;        /* next user heap VA */
    uint32_t        wait_ticks;       /* ticks since last scheduled (aging) */
    uint32_t        user_pd;          /* user page directory (physical) */
    uint32_t       *user_pt[USER_WINDOW_COUNT]; /* heap windows PDE 256..259 */
    uint32_t        user_frames[MAX_USER_FRAMES];
    uint32_t        user_frame_count;
} task_t;

typedef struct {
    const char     *name;
    void          (*entry)(void);
    task_priority_t priority;
    uint32_t        step_budget;       /* 0 = unlimited */
    uint32_t        cpu_budget_ticks;  /* 0 = unlimited */
    uint32_t        deadline_ms;       /* 0 = none */
} agent_spec_t;

void    sched_init(void);

/* Legacy helper: NORMAL priority, no budgets. */
int     task_create(const char *name, void (*entry)(void));

/* Agent-aware creation. Returns pid, or -1 when the table is full. */
int     task_create_agent(const agent_spec_t *spec);

/* Ring3 agent with a private address space. Returns pid or -1. */
int     task_create_user(const char *name, uint32_t role,
                         task_priority_t priority, uint32_t caps,
                         uint32_t tool_mask, uint32_t mem_page_quota);

void    sched_start(void) __attribute__((noreturn));

void    schedule(void);
void    sched_tick(void);          /* called from the PIT IRQ, after EOI */
void    sched_exit_current(void) __attribute__((noreturn));
int     sched_current_pid(void);
uint32_t sched_task_count(void);
task_t *sched_current(void);
int     sched_current_killed(void);

/* Free DEAD/KILLED slots (and their frames) except the caller/idle. */
void    sched_reap(void);

/* Look up a live or recently dead task by pid. */
task_t *sched_find_pid(int pid);

/* ---- watchdog heartbeats (Milestone G) ---- */
int     sched_set_heartbeat(int pid, uint32_t ms); /* 0 = disable */
int     sched_heartbeat(void);                     /* called from syscall */

/* Kill another agent by pid (CAP_ADMIN chaos/recovery path). */
int     agent_kill_pid(int pid, uint32_t ev, uint32_t arg);

/* Pause/resume another agent (CAP_ADMIN). Returns 0/-1. */
int     agent_pause(int pid);
int     agent_resume(int pid);

/* Re-prioritize another agent (operator path). prio is PRIO_LOW/NORMAL/HIGH. */
int     agent_set_priority(int pid, int prio);

/* Kill the calling agent and schedule away permanently. */
void    sched_kill_current(uint32_t ev, uint32_t arg) __attribute__((noreturn));

/* ---- agent supervision API (kernel side, also reachable via int 0x80) ---- */
int     agent_step(void);                       /* returns step number or -1 */
int     agent_await_tool(uint32_t tool_id);     /* sleeps until tool completes */
int     agent_tool_done(uint32_t tool_id, int32_t result); /* wakes waiters */
void    agent_sleep_ms(uint32_t ms);

/* Map one zeroed page at the agent heap pointer, honouring its quota. */
int     agent_mem_alloc(void);

void    agent_dump(void);
const char *task_state_name(task_state_t s);
const char *task_priority_name(task_priority_t p);

/* Called by the entry trampoline on a brand-new task stack. */
void    task_start_current(void);

#endif
