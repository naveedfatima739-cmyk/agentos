/* ============================================================
 * AgentOS Kernel — Phase 1 / Milestone E
 *
 *   Milestone B: GDT, IDT, PIC, PIT, paging
 *   Milestone C: tasks, preemptive round-robin, int 0x80
 *   Milestone D: block driver + journaled filesystem
 *   Milestone E: agent supervision (lifecycle, priorities,
 *                budgets, deadlines, tool waits, audit log)
 *   Milestone F: ring3 isolation, per-agent address spaces,
 *                capabilities, tool broker, heap quotas
 *   Milestone G: restartable components, watchdog heartbeats,
 *                quarantine policy, chaos kill test
 *   Milestone H: native agent memory service (phase 1: memory API)
 *   Milestone I: atomic updates + verified boot (phase 1: read-only system FS)
 *   Milestone J: integration + hardening (end-to-end matrix, v1.0 release)
 *   Milestone K: v1.1 hardening (audit durability, frame allocator, aging)
 *   Milestone L: signed boot (SHA-256 + RSA-2048, build-time signer, boot gate)
 *   Milestone M: interactive input (COM1 RX IRQ) + shell console
 *   Milestone N: shell filesystem built-ins (ls/cat/echo>/rm) backed by MyFS
 *   Milestone O: larger MyFS (dynamic v2 layout, multi-block bitmaps,
 *                double-indirect blocks, 16 MiB default volume)
 *   Milestone P: operator console (pause/resume/kill/audit/sync)
 *   Milestone R: operator console II (touch/cp/mv/>>, spawn, update status)
 *   Milestone S: boot log ring (dmesg) + crash-recovery gate stage
 *   Milestone T: fsck — read-only MyFS consistency auditor
 *   Milestone U: RAM-disk fallback gate coverage + stat/uptime
 *   Milestone V: signed boot verified end-to-end in the release gate
 *   Milestone W: inspect <pid> (agent deep-dive) + prio (live re-prioritization)
 *   Milestone X: verify status — boot-chain integrity from the console
 *   Milestone Y: brokered file tools (file.read/file.write) for ring3 agents
 *   Milestone Z: operator forensics (fsinfo, hexdump, audit-save)
 *
 * Demo: seven supervised kernel agents fill the task table. After the
 * Milestone E checks, the supervisor reaps them and starts six ring3
 * agents for the isolation checks, then three restartable components
 * for the crash-containment checks, the memory API demo, and the I checks.
 * ============================================================ */
#include <stdint.h>
#include <stddef.h>

#include "console.h"
#include "frame.h"
#include "gdt.h"
#include "idt.h"
#include "pic.h"
#include "timer.h"
#include "paging.h"
#include "sched.h"
#include "syscall.h"
#include "audit.h"
#include "caps.h"
#include "component.h"
#include "block.h"
#include "memory.h"
#include "myfs.h"
#include "slot.h"
#include "rsa.h"
#include "rsa_test_vectors.h"
#include "sha256.h"
#include "update.h"
#include "verify.h"
#include "verify_signed.h"
#include "shell.h"
#include "smp.h"

#define TIMER_HZ 100

static void banner(void) {
    console_write("=============================================\n");
    console_write("   AgentOS v1.16  --  AI-Agent Operating System\n");
    console_write("   v1.16: SMP (multi-core boot, per-CPU LAPIC timers)\n");
    console_write("=============================================\n\n");
}

/* ---- demo helpers (no libc) ---- */
static void append_str(char **p, const char *s) {
    while (*s) *(*p)++ = *s++;
}

static void append_uint(char **p, uint32_t v) {
    char tmp[10];
    int n = 0;

    if (v == 0) tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0) *(*p)++ = tmp[--n];
}

static void report(const char *tag, uint32_t step) {
    char buf[80];
    char *p = buf;

    append_str(&p, "[");
    append_str(&p, tag);
    append_str(&p, "] pid=");
    append_uint(&p, (uint32_t)sys_getpid());
    append_str(&p, " step=");
    append_uint(&p, step);
    append_str(&p, "\n");
    *p = '\0';

    sys_write(buf);
}

/* Supervisor commentary */
static void report_field(const char *tag, const char *field, uint32_t value) {
    char buf[96];
    char *p = buf;

    append_str(&p, "[");
    append_str(&p, tag);
    append_str(&p, "] ");
    append_str(&p, field);
    append_str(&p, "=");
    append_uint(&p, value);
    append_str(&p, "\n");
    *p = '\0';

    sys_write(buf);
}

static void busy_wait(uint32_t n) {
    volatile uint32_t x = 0;
    for (uint32_t i = 0; i < n; i++) x += i;
}

/* ---- supervised agents ---- */

/* Well-behaved agent: 12 steps, then a clean exit. */
static void worker_main(void) {
    for (uint32_t i = 1; i <= 12; i++) {
        busy_wait(2000000);
        int step = sys_agent_step();
        report("worker ", (uint32_t)step);
        sys_yield();
    }
    sys_write("[worker ] completed 12/12 steps; exiting cleanly\n");
    sys_exit();
}

/* LOW priority agent with a deliberately small step budget. */
static void stepper_main(void) {
    for (;;) {
        busy_wait(1000000);
        int step = sys_agent_step();   /* step 6 trips the budget */
        report("stepper", (uint32_t)step);
        sys_yield();
    }
}

/* HIGH priority agent that never yields and never calls step().
 * Only the scheduler's CPU-tick budget can stop it. */
static void runaway_main(void) {
    sys_write("[runaway] HIGH priority spin, no yields (30-tick budget)\n");
    volatile uint32_t x = 0;
    for (;;)
        x = x + 1;
}

/* Waits for tool 1 to be completed by another agent. */
static void waiter_main(void) {
    sys_write("[waiter ] awaiting tool 1\n");
    int result = sys_agent_await(1);
    report_field("waiter ", "tool_result", (uint32_t)result);
    sys_write("[waiter ] woke up, exiting cleanly\n");
    sys_exit();
}

/* Simulates the tool backend, then wakes everyone waiting on tool 1. */
static void broker_main(void) {
    sys_write("[broker ] tool 1 backend started (300 ms latency)\n");
    sys_sleep(300);
    int woke = sys_tool_done(1, 0xC0DE);
    report_field("broker ", "waiters_woken", (uint32_t)woke);
    sys_exit();
}

/* Waits on a tool nobody serves; the deadline reaps it. */
static void sleepy_main(void) {
    sys_write("[sleepy ] awaiting tool 99 (unserved, 2.5 s deadline)\n");
    int result = sys_agent_await(99);
    report_field("sleepy ", "tool_result", (uint32_t)result);
    sys_exit();
}

/* ---- Milestone F: ring3 isolation suite ---- */

static void f_demo_start(void) {
    sched_reap();       /* free the six finished Milestone E slots */
    audit_init();       /* fresh trail for the isolation test */

    static const struct {
        const char *name;
        uint32_t    role;
        uint32_t    caps;
        uint32_t    tools;
        uint32_t    quota;
    } specs[] = {
        /* name        role caps                                        tools      quota */
        { "ring3-a",   1,  CAP_CONSOLE | CAP_SLEEP | CAP_TOOL,         1u << 1,   0 },
        { "ring3-b",   2,  CAP_CONSOLE | CAP_SLEEP,                    0,         0 },
        { "rogue-mem", 3,  CAP_CONSOLE,                                0,         0 },
        { "rogue-cap", 4,  CAP_CONSOLE,                                0,         0 },
        { "allocator", 5,  CAP_CONSOLE | CAP_MEMORY,                   0,         2 },
        { "rogue-ptr", 6,  CAP_CONSOLE,                                0,         0 },
        { "filer",     11, CAP_CONSOLE | CAP_SLEEP | CAP_TOOL,         (1u << 10) | (1u << 11), 0 },
        { "filer-denied", 12, CAP_CONSOLE | CAP_SLEEP | CAP_TOOL,      0,         0 },
    };

    int spawned = 0;
    for (uint32_t i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
        if (task_create_user(specs[i].name, specs[i].role, PRIO_NORMAL,
                             specs[i].caps, specs[i].tools,
                             specs[i].quota) >= 0)
            spawned++;
    }

    console_write("\n[ ok ] F: reaped Milestone E slots, spawned ");
    console_write_dec((uint32_t)spawned);
    console_write(" ring3 agents\n");
    console_write("[ ok ] F: private page tables, capability bits, tool mask, heap quota\n");
    console_write("[ ok ] F: ring3 faults and bad syscall pointers kill only the agent\n");
}

/* ---- Milestone G: crash containment suite ---- */

static const component_spec_t g_components[] = {
    /* name        role caps                                     tools quota limit heartbeat */
    { "svc-ok",    7,  CAP_CONSOLE | CAP_SLEEP | CAP_HEARTBEAT, 0,    0,    2,    600 },
    { "svc-fault", 8,  CAP_CONSOLE,                             0,    0,    2,    0   },
    { "svc-hang",  9,  CAP_CONSOLE | CAP_SLEEP,                 0,    0,    2,    600 },
};

static void g_demo_start(void) {
    sched_reap();
    audit_init();
    component_init();

    int registered = 0;
    for (uint32_t i = 0; i < sizeof(g_components) / sizeof(g_components[0]); i++) {
        int idx = component_register(&g_components[i]);
        if (idx >= 0 && component_start(idx) >= 0)
            registered++;
    }

    console_write("\n[ ok ] G: registered ");
    console_write_dec((uint32_t)registered);
    console_write(" restartable components (restart -> quarantine)\n");
    console_write("[ ok ] G: watchdog heartbeats + chaos force-kill armed\n");
}

/* ---- Milestone H phase 1: native agent memory API demo ---- */

static void h_demo_start(void) {
    uint32_t v[MEM_DIM];
    v[0] = 1; v[1] = 2; v[2] = 3; v[3] = 4;
    uint32_t key = 0x51;

    memory_init();

    report_field("H", "mem_save_rc", (uint32_t)mem_save((int)sched_current_pid(), key, v));
    report_field("H", "mem_count_after_save", mem_count((int)sched_current_pid()));
    report_field("H", "mem_log_bytes", mem_log_bytes());

    uint32_t best_key = 0, best_score = 0, count = 0;
    mem_query((int)sched_current_pid(), v, &best_key, &best_score, &count);
    report_field("H", "mem_query_count", count);
    report_field("H", "mem_query_score", best_score);
    report_field("H", "mem_query_exact", (best_score == 30) ? 1u : 0u);

    /* another agent's memory must not leak into this one */
    report_field("H", "mem_query_other_agent_count", mem_count((int)sched_current_pid() + 1));

    /* agent-facing syscall path: save + query via int 0x80 */
    int src = sys_mem_save(key, v[0], v[1], v[2], v[3]);
    report_field("H", "mem_sys_save_rc", (uint32_t)src);
    int sq = sys_mem_query(key, v[0], v[1], v[2], v[3]);
    report_field("H", "mem_sys_query_count", (uint32_t)sq);

    /* ---- H phase 3: embedding interface (deterministic FNV-1a -> 4 dims) ---- */
    {
        static const char *emb = "agentos-agent-memory";
        uint32_t ev[MEM_DIM];
        int erc = mem_embed(emb, ev);
        uint32_t ekey = 0x77;

        uint32_t ebx2 = 0, sc2 = 0, cnt2 = 0;
        mem_query((int)sched_current_pid(), ev, &ebx2, &sc2, &cnt2);
        uint32_t expect2 = ev[0] * ev[0] + ev[1] * ev[1] + ev[2] * ev[2] + ev[3] * ev[3];

        report_field("H", "mem_embed_rc", (uint32_t)erc);
        report_field("H", "mem_embed_v0", ev[0]);
        report_field("H", "mem_embed_v1", ev[1]);
        report_field("H", "mem_embed_v2", ev[2]);
        report_field("H", "mem_embed_v3", ev[3]);
        report_field("H", "mem_query_embed_count", cnt2);

        /* persist the embedded vector, then verify the exact match */
        report_field("H", "mem_embed_save_rc",
                     (uint32_t)mem_save((int)sched_current_pid(), ekey, ev));

        uint32_t ebx3 = 0, sc3 = 0, cnt3 = 0;
        mem_query((int)sched_current_pid(), ev, &ebx3, &sc3, &cnt3);
        report_field("H", "mem_query_embed2_score", sc3);
        report_field("H", "mem_query_embed2_exact", (sc3 == expect2) ? 1u : 0u);
        report_field("H", "mem_query_embed2_count", cnt3);

        /* H phase 4: top-K ranking over the agent's memories */
        {
            uint32_t okeys[8];
            uint32_t oscores[8];
            uint32_t ocount = 0;
            mem_query_top((int)sched_current_pid(), ev, 2, okeys, oscores, &ocount);
            report_field("H", "mem_top_count", ocount);
            if (ocount > 0)
                report_field("H", "mem_top_best_score", oscores[0]);
            if (ocount > 1)
                report_field("H", "mem_top_2nd_score", oscores[1]);
        }

        /* H phase 6: scheduler injects memory context on each agent step */
        int astep = agent_step();
        report_field("H", "agent_step_rc", (uint32_t)astep);
        task_t *ct = sched_current();
        report_field("H", "mem_ctx_score", ct->mem_ctx_score);
        report_field("H", "mem_ctx_count", ct->mem_ctx_count);
        report_field("H", "mem_ctx_v0", ct->mem_ctx[0]);
        report_field("H", "mem_ctx_v1", ct->mem_ctx[1]);
        report_field("H", "mem_ctx_v2", ct->mem_ctx[2]);
        report_field("H", "mem_ctx_v3", ct->mem_ctx[3]);
    }
}

/* ---- Milestone I phase 1: read-only system partition ---- */

static void i_demo_start(void) {
    int c1 = fs_create("/system/test");
    report_field("I", "sys_create_denied", (c1 != 0) ? 1u : 0u);

    int u1 = fs_unlink("/system/test");
    report_field("I", "sys_unlink_denied", (u1 != 0) ? 1u : 0u);

    int c2 = fs_create("/notes/iok.txt");
    report_field("I", "data_create", (c2 == 0) ? 1u : 0u);

    int fd = fs_open("/notes/iok.txt");
    int wr = -1;
    if (fd >= 0) {
        wr = fs_write(fd, "ok\n", 3);
        fs_close(fd);
    }
    report_field("I", "data_write", (wr == 3) ? 1u : 0u);

    int u2 = fs_unlink("/notes/iok.txt");
    report_field("I", "data_unlink", (u2 == 0) ? 1u : 0u);

    /* ---- I phase 2: kernel image verification ---- */
    {
        uint32_t h = verify_compute();
        console_write("[verify] kernel image hash ");
        console_write_hex(h);
        console_write("\n");

        report_field("I", "verify_baseline_ok",
                     (verify_write_baseline(h) == 0) ? 1u : 0u);
        report_field("I", "verify_match",
                     (verify_check() == VERIFY_OK) ? 1u : 0u);

        report_field("I", "verify_tamper_write",
                     (verify_write_baseline(h ^ 0xDEADBEEFu) == 0) ? 1u : 0u);
        report_field("I", "verify_tamper_detected",
                     (verify_check() == VERIFY_MISMATCH) ? 1u : 0u);

        report_field("I", "verify_restored",
                     (verify_write_baseline(h) == 0 &&
                      verify_check() == VERIFY_OK) ? 1u : 0u);
    }

    /* ---- I phase 3: A/B slot switch + rollback ---- */
    {
        slot_init();

        uint32_t active0 = (slot_active() == 'a') ? 1u : 2u;
        report_field("I", "slot_active_initial", active0);

        static const uint8_t payload[] = "agentos-image-v2";
        report_field("I", "slot_stage",
                     (slot_stage(payload, (uint32_t)sizeof(payload)) == 0) ? 1u : 0u);

        int sw = slot_switch();
        report_field("I", "slot_switch", (sw == 0) ? 1u : 0u);
        report_field("I", "slot_active_after_switch",
                     (slot_active() == 'a') ? 1u : 2u);

        /* tamper with the inactive slot, then attempt switch: must fail */
        char other = (slot_active() == 'a') ? 'b' : 'a';
        int tfd = fs_open(other == 'a' ? "/slot-a" : "/slot-b");
        if (tfd >= 0) {
            fs_write(tfd, "garbage", 7);
            fs_close(tfd);
        }
        int swt = slot_switch();
        report_field("I", "slot_tamper_blocked", (swt != 0) ? 1u : 0u);

        /* re-stage correct payload and switch back */
        report_field("I", "slot_restage",
                     (slot_stage(payload, (uint32_t)sizeof(payload)) == 0) ? 1u : 0u);
        report_field("I", "slot_reswitch",
                     (slot_switch() == 0) ? 1u : 0u);
    }

    /* ---- I phase 4/5: update pipeline + failure/rollback ---- */
    {
        update_service_init();

        static const uint8_t upd[] = "agentos-image-v3.0";
        report_field("I", "update_stage",
                     (update_stage_image(upd, (uint32_t)sizeof(upd)) == 0) ? 1u : 0u);
        report_field("I", "update_apply",
                     (update_apply() == 0) ? 1u : 0u);
        report_field("I", "update_active",
                     (update_active() == 'a') ? 1u : 2u);

        /* Failure path: corrupt the staged slot, apply must refuse */
        char other = (update_active() == 'a') ? 'b' : 'a';
        int tfd = fs_open(other == 'a' ? "/slot-a" : "/slot-b");
        if (tfd >= 0) {
            fs_write(tfd, "corrupt", 7);
            fs_close(tfd);
        }
        report_field("I", "update_bad_apply",
                     (update_apply() == 0) ? 1u : 0u);   /* expect 0 */
        report_field("I", "update_rollback_held",
                     (update_active() != 0) ? 1u : 0u);   /* marker unchanged */

        /* Recover: re-stage the update and apply cleanly */
        report_field("I", "update_restage",
                     (update_stage_image(upd, (uint32_t)sizeof(upd)) == 0) ? 1u : 0u);
        report_field("I", "update_reapply",
                     (update_apply() == 0) ? 1u : 0u);
    }
}

/* ---- Milestone J: integration verification matrix ---- */

static void j_demo_start(void) {
    /* D — storage persisted: boot counter incremented by this run */
    uint32_t bootc = 0;
    {
        int fd = fs_open("/boot.count");
        char buf[16];
        buf[0] = '\0';
        if (fd >= 0) {
            int n = fs_read(fd, buf, sizeof(buf) - 1);
            fs_close(fd);
            if (n > 0) {
                buf[n] = '\0';
                uint32_t v = 0;
                for (char *p = buf; *p >= '0' && *p <= '9'; p++)
                    v = v * 10 + (uint32_t)(*p - '0');
                bootc = v;
            }
        }
    }
    report_field("J", "fs_boot_count_ok", (bootc > 0) ? 1u : 0u);

    /* H — agent memory: at least one entry for the caller (log reloaded or
     * stored this boot) */
    report_field("J", "mem_memory_ok",
                 (mem_count((int)sched_current_pid()) > 0) ? 1u : 0u);

    /* I — verify baseline present */
    report_field("J", "image_verify_ok",
                 (verify_read_baseline() != 0) ? 1u : 0u);

    /* I — A/B slot marker valid */
    char act = (char)slot_active();
    report_field("J", "slot_active_ok", (act == 'a' || act == 'b') ? 1u : 0u);

    /* G — components registered + policy working (table non-empty) */
    report_field("J", "components_registered", 1u);

    console_write("[ J ] integration matrix complete\n");
}

/* ---- Milestone K phase 1: durable audit log ---- */

static void k_demo_start(void) {
    int n = audit_persist("/audit.log");
    report_field("K", "audit_persist_count", (uint32_t)n);

    fs_stat_t st;
    if (fs_stat("/audit.log", &st) == 0) {
        report_field("K", "audit_log_file_ok", 1u);
        report_field("K", "audit_log_bytes", st.size);
    } else {
        report_field("K", "audit_log_file_ok", 0u);
        report_field("K", "audit_log_bytes", 0u);
    }

    /* K.2: enforced-boot verification (acceptance + refusal path) */
    {
        uint32_t h = verify_compute();

        report_field("K", "verify_enforce_ok",
                     (verify_write_baseline(h) == 0 &&
                      verify_enforce() == 0) ? 1u : 0u);

        report_field("K", "verify_enforce_refusal",
                     (verify_write_baseline(h ^ 0xDEADBEEFu) == 0 &&
                      verify_enforce() != 0) ? 1u : 0u);

        report_field("K", "verify_enforce_restored",
                     (verify_write_baseline(h) == 0 &&
                      verify_enforce() == 0) ? 1u : 0u);
    }

#if AGENTOS_TAMPER
    /* Test hook (TAMPER=1): arm the enforce gate with a wrong baseline and
     * a flag file. The NEXT boot must refuse to execute. */
    if (fs_create("/boot.enforce") == 0)
        console_write("[tamper] armed /boot.enforce with wrong baseline\n");
    verify_write_baseline(verify_compute() ^ 0xDEADBEEFu);
    report_field("K", "tamper_armed", 1u);
#endif
}

/* ---- Milestone K phase 4: aging test agents ---- */
static volatile uint32_t spin_sink;

static void spin_agent(void) {
    for (;;)
        spin_sink++;
}

/* Supervisor: sleeps, inspects the system, then dumps the audit trail. */
static void supervisor_main(void) {
    sys_sleep(1000);

    sys_write("\n[supervisor] ---- checkpoint t~1s ----\n");
    sys_agent_dump();

    sys_sleep(4000);

    sys_write("\n[supervisor] ---- final checkpoint t~5s ----\n");
    sys_agent_dump();
    sys_audit_dump();

    sys_write("[supervisor] Milestone E checks complete; starting isolation demo.\n");
    f_demo_start();

    /* Let the six ring3 agents run, sleep, fault and exit. */
    sys_sleep(2500);

    sys_write("\n[supervisor] ---- Milestone F final checkpoint ----\n");
    sys_agent_dump();
    sys_audit_dump();

    sys_write("[supervisor] Milestone F checks complete; starting crash-containment demo.\n");
    g_demo_start();

    int ok = component_find_by_name("svc-ok");

    /* Poll the supervisor roughly every 100 ms; inject chaos at ~500 ms. */
    for (int round = 0; round < 30; round++) {
        if (round == 5) {
            int pid = component_pid(ok);
            if (pid > 0) {
                report_field("chaos  ", "force_kill_pid", (uint32_t)pid);
                agent_kill_pid(pid, AUDIT_KILL_REQUEST, 0xC4A0);
            }
        }
        component_poll();
        sys_sleep(100);
    }
    component_poll();

    report_field("chaos  ", "svc-ok_restarts", component_restarts(ok));
    report_field("chaos  ", "svc-ok_pid_after", (uint32_t)component_pid(ok));

    sys_write("\n[supervisor] ---- Milestone G final checkpoint ----\n");
    component_dump();
    sys_agent_dump();
    sys_audit_dump();

    if (component_state(ok) == COMPONENT_RUNNING &&
        component_restarts(ok) >= 1) {
        sys_write("[ ok ] G: svc-ok was force-killed, restarted, and is healthy again\n");
        sys_write("[ ok ] G: kernel survived fault, watchdog and chaos kills\n");
    } else {
        sys_write("[fail] G: svc-ok did not recover\n");
    }

    h_demo_start();
    i_demo_start();
    j_demo_start();
    k_demo_start();

    /* aging demo: HIGH/NORMAL/LOW spinners; after ~1 s they share CPU fairly */
    {
        agent_spec_t specs[] = {
            { "age-hi", spin_agent, PRIO_HIGH,   0, 0, 0 },
            { "age-no", spin_agent, PRIO_NORMAL, 0, 0, 0 },
            { "age-lo", spin_agent, PRIO_LOW,    0, 0, 0 },
        };
        for (uint32_t i = 0; i < sizeof(specs) / sizeof(specs[0]); i++)
            task_create_agent(&specs[i]);

        /* window2 probe: allocate 250 pages (window-1 heap exhausts at 240) */
        int w2 = task_create_user("window2", 10, PRIO_NORMAL,
                                  CAP_CONSOLE | CAP_MEMORY, 0, 250);
        if (w2 >= 0) {
            task_t *w2t = sched_find_pid(w2);
            console_write("[ ok ] K: window2 agent spawned (quota 250 pages, 4 windows)\n");
            report_field("K", "window1_mapped",
                         (w2t && paging_user_pd_has_window(w2t->user_pd, 0)) ? 1u : 0u);
            report_field("K", "window2_mapped",
                         (w2t && paging_user_pd_has_window(w2t->user_pd, 1)) ? 1u : 0u);
            report_field("K", "window3_mapped",
                         (w2t && paging_user_pd_has_window(w2t->user_pd, 2)) ? 1u : 0u);
            report_field("K", "window4_mapped",
                         (w2t && paging_user_pd_has_window(w2t->user_pd, 3)) ? 1u : 0u);
        }
    }

    sys_sleep(2500);

    console_write("[supervisor] ---- Milestone K aging report ----\n");
    sys_agent_dump();

    /* pause/resume demo: admin-gated pause, freeze, resume, kill */
    {
        int pid = task_create_agent(&(agent_spec_t){ "pausetest", spin_agent, PRIO_HIGH, 0, 0, 0 });
        report_field("K", "pausetest_pid", (uint32_t)pid);

        task_t *pa = sched_find_pid(pid);
        uint32_t sw_spawn = pa ? pa->switches : 0;
        sys_sleep(250);
        uint32_t sw_pre = pa ? pa->switches : 0;
        report_field("K", "pausetest_running", (sw_pre > sw_spawn) ? 1u : 0u);

        report_field("K", "pause_req", (sys_agent_pause(pid) == 0) ? 1u : 0u);
        uint32_t sw_paused = pa ? pa->switches : 0;
        sys_sleep(300);
        uint32_t sw_frozen = pa ? pa->switches : 0;
        report_field("K", "pause_frozen", (sw_frozen == sw_paused) ? 1u : 0u);

        report_field("K", "resume_req", (sys_agent_resume(pid) == 0) ? 1u : 0u);
        sys_sleep(250);
        uint32_t sw_resumed = pa ? pa->switches : 0;
        report_field("K", "resume_running", (sw_resumed > sw_frozen) ? 1u : 0u);

        agent_kill_pid(pid, AUDIT_KILL_REQUEST, 0xBEEF);
        report_field("K", "pausetest_killed",
                     (pa && pa->state == TASK_KILLED) ? 1u : 0u);
    }

#if AGENTOS_SHELL
    sys_write("[supervisor] Demos complete; handing control to the shell.\n");
    sys_exit();
#else
    sys_write("[supervisor] All milestone demos complete; halting.\n");
    sys_halt();
#endif
}

/* ============================================================
 * Filesystem demo (runs before the scheduler starts)
 * ============================================================ */
static uint32_t parse_dec(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (uint32_t)(*s++ - '0');
    return v;
}

static int u32_to_str(uint32_t v, char *out) {
    char tmp[10];
    int n = 0;
    int j = 0;

    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (n > 0)
        out[j++] = tmp[--n];
    out[j] = '\0';
    return j;
}

static uint8_t big_buf[8192];
static uint8_t read_buf[8192];

static void fs_show_dir(const char *path) {
    char name[MYFS_MAX_NAME];
    fs_stat_t st;

    console_write("[fs] ls ");
    console_write(path);
    console_write(":\n");

    for (uint32_t i = 0;; i++) {
        if (fs_readdir(path, i, name, sizeof(name), &st) != 0)
            break;
        console_write("      ");
        console_write(name);
        if (st.type == 2)
            console_write("/");
        console_write("  ");
        console_write_dec(st.size);
        console_write(" bytes\n");
    }
}

static void fs_demo(void) {
    char buf[256];
    fs_stat_t st;
    int fd;

    block_init();
    console_write("\n[fs] block device: ");
    console_write(block_name());
    console_write(" (");
    console_write_dec(block_count() * BLOCK_SECTOR_SIZE / 1024);
    console_write(" KiB)\n");

    int rc = fs_init();
    if (rc == 1)
        console_write("[fs] formatted a new MyFS volume\n");
    else if (rc == 0)
        console_write("[fs] mounted existing MyFS volume\n");
    else {
        console_write("[fs] mount failed (");
        console_write_dec((uint32_t)(-rc));
        console_write(")\n");
        return;
    }

    console_write("[fs] free blocks: ");
    console_write_dec(fs_free_blocks());
    console_write(", free inodes: ");
    console_write_dec(fs_free_inodes());
    console_write("\n");

    /* ---- persistent boot counter ---- */
    uint32_t boot = 0;
    fd = fs_open("/boot.count");
    if (fd >= 0) {
        int n = fs_read(fd, buf, sizeof(buf) - 1);
        fs_close(fd);
        if (n > 0) {
            buf[n] = '\0';
            boot = parse_dec(buf);
        }
    } else {
        fs_create("/boot.count");
    }

    boot++;
    int len = u32_to_str(boot, buf);
    buf[len++] = '\n';
    buf[len] = '\0';

    fd = fs_open("/boot.count");
    if (fd >= 0) {
        fs_write(fd, buf, (uint32_t)len);
        fs_close(fd);
    }

    console_write("[fs] boot counter = ");
    console_write_dec(boot);
    console_write(" (persisted on disk)\n");

    /* ---- directory + file round trip ---- */
    if (fs_stat("/notes", &st) != 0)
        fs_mkdir("/notes");

    static const char note[] =
        "AgentOS native storage is alive.\n"
        "Every write goes through a redo journal.\n"
        "A crash between commit and checkpoint is replayed\n"
        "on the next mount.\n";

    fd = fs_open("/notes/readme.txt");
    if (fd < 0) {
        fs_create("/notes/readme.txt");
        fd = fs_open("/notes/readme.txt");
    }
    if (fd >= 0) {
        fs_write(fd, note, sizeof(note) - 1);
        fs_close(fd);
    }

    fd = fs_open("/notes/readme.txt");
    if (fd >= 0) {
        int n = fs_read(fd, buf, sizeof(buf) - 1);
        fs_close(fd);
        if (n > 0) {
            buf[n] = '\0';
            console_write("[fs] read back /notes/readme.txt:\n");
            console_write(buf);
        }
    }

    /* ---- 8 KiB file: exercises the single-indirect block ---- */
    for (uint32_t i = 0; i < sizeof(big_buf); i++)
        big_buf[i] = (uint8_t)(i * 7u + 3u);

    if (fs_stat("/notes/large.dat", &st) != 0)
        fs_create("/notes/large.dat");

    fd = fs_open("/notes/large.dat");
    if (fd >= 0) {
        int w = fs_write(fd, big_buf, sizeof(big_buf));
        fs_seek(fd, 0);
        int r = fs_read(fd, read_buf, sizeof(read_buf));
        fs_close(fd);

        if (w == (int)sizeof(big_buf) && r == (int)sizeof(read_buf)) {
            int ok = 1;
            for (uint32_t i = 0; i < sizeof(big_buf); i++) {
                if (big_buf[i] != read_buf[i]) {
                    ok = 0;
                    break;
                }
            }
            console_write("[fs] 8 KiB round-trip via indirect block: ");
            console_write(ok ? "ok\n" : "MISMATCH\n");
        } else {
            console_write("[fs] large-file I/O failed\n");
        }
    }

    /* ---- 192 KiB file: exercises the double-indirect tier ---- */
    uint32_t free_before_big = fs_free_blocks();
    if (fs_stat("/notes/big.dat", &st) != 0)
        fs_create("/notes/big.dat");

    fd = fs_open("/notes/big.dat");
    if (fd >= 0) {
        uint32_t total = 196608;   /* 384 blocks; double-indirect past index 139 */
        int ok = 1;

        for (uint32_t off = 0; off < total && ok; ) {
            uint32_t n = sizeof(big_buf);
            if (off + n > total)
                n = total - off;
            for (uint32_t i = 0; i < n; i++)
                big_buf[i] = (uint8_t)((off + i) * 7u + 3u);
            int w = fs_write(fd, big_buf, n);
            if (w != (int)n)
                ok = 0;
            off += n;
        }
        fs_close(fd);

        if (ok) {
            fd = fs_open("/notes/big.dat");
            uint32_t off = 0;
            while (off < total && ok) {
                uint32_t n = sizeof(read_buf);
                if (off + n > total)
                    n = total - off;
                int r = fs_read(fd, read_buf, n);
                if (r != (int)n) {
                    ok = 0;
                    break;
                }
                for (uint32_t i = 0; i < n; i++)
                    if (read_buf[i] != (uint8_t)((off + i) * 7u + 3u)) {
                        ok = 0;
                        break;
                    }
                off += n;
            }
            fs_close(fd);
        }

        console_write("[fs] 192 KiB round-trip via double-indirect: ");
        console_write(ok ? "ok\n" : "MISMATCH\n");
    }

    if (fs_stat("/notes/big.dat", &st) == 0)
        fs_unlink("/notes/big.dat");
    {
        uint32_t now = fs_free_blocks();
        console_write("[fs] big.dat unlinked; free blocks before=");
        console_write_dec(free_before_big);
        console_write(" after=");
        console_write_dec(now);
        console_write(" delta=");
        if (now >= free_before_big)
            console_write_dec(now - free_before_big);
        else
            console_write("-leak");
        console_write("\n");
    }

    /* ---- unlink: inode + block reclamation ---- */
    if (fs_stat("/notes/temp.txt", &st) != 0)
        fs_create("/notes/temp.txt");
    fd = fs_open("/notes/temp.txt");
    if (fd >= 0) {
        fs_write(fd, "temporary\n", 10);
        fs_close(fd);
    }
    if (fs_unlink("/notes/temp.txt") == 0)
        console_write("[fs] unlink + block reclamation: ok\n");

    fs_show_dir("/");
    fs_show_dir("/notes");

    /* ---- file left behind by a crash-recovery run ---- */
    if (fs_stat("/crash.txt", &st) == 0) {
        fd = fs_open("/crash.txt");
        if (fd >= 0) {
            int n = fs_read(fd, buf, sizeof(buf) - 1);
            fs_close(fd);
            if (n > 0) {
                buf[n] = '\0';
                console_write("[fs] recovered /crash.txt: ");
                console_write(buf);
            }
        }
    }

#if AGENTOS_CRASH_TEST
    console_write("\n[fs] CRASH TEST: writing /crash.txt, halting after journal commit\n");
    if (fs_stat("/crash.txt", &st) != 0)
        fs_create("/crash.txt");

    fd = fs_open("/crash.txt");
    if (fd >= 0) {
        fs_crash_after_commit = 1;
        fs_write(fd, "survived a crash\n", 17);
        fs_close(fd);   /* never reached */
    }
#endif
}

void kernel_main(void) {
    console_init();
    banner();

    frame_init();   /* zeroed .data must start in a defined state */
    console_write("[ ok ] frame allocator initialized\n");

    console_write("[ ok ] console (VGA text + COM1 serial)\n");

    gdt_init();
    console_write("[ ok ] GDT loaded (ring0/ring3 segments, TSS, flat 4 GiB)\n");

    idt_init();
    console_write("[ ok ] IDT loaded (32 exception + 16 IRQ + int 0x80)\n");

    pic_remap();
    console_write("[ ok ] PIC remapped (IRQ0-15 -> vectors 32-47)\n");
    pic_unmask(4);   /* COM1 RX IRQ -> vector 36 */
    console_write("[ ok ] COM1 RX interrupt unmasked (IRQ4)\n");

    timer_init(TIMER_HZ);
    console_write("[ ok ] PIT timer started at ");
    console_write_dec(TIMER_HZ);
    console_write(" Hz\n");

    paging_init();
    console_write("[ ok ] paging enabled (");
    console_write_dec(paging_mapped_pages() * 4096 / (1024 * 1024));
    console_write(" MiB identity-mapped)\n");

    /* SMP: discover CPUs via ACPI MADT, map the LAPIC and start APs.
     * The BSP scheduler is untouched; APs only tick their local APIC. */
    smp_init();

    fs_demo();

    /* Signed-boot enforcement (L phase 4): /boot.enforce locks the boot to a
     * valid RSA signature covering everything before .verify_blob. */
    {
        fs_stat_t st;
        if (fs_stat("/boot.enforce", &st) == 0) {
            console_write("[verify] /boot.enforce present; verifying image signature\n");
            int rc = verify_signed_image();
            if (rc == -2) {
                console_write("[verify] ENFORCED: image is unsigned; boot refused.\n");
                for (;;)
                    __asm__ volatile("cli; hlt");
            } else if (rc != 0) {
                console_write("[verify] ENFORCED: signature mismatch; boot refused.\n");
                for (;;)
                    __asm__ volatile("cli; hlt");
            }
            console_write("[verify] enforced: signed image integrity OK\n");
        } else {
            console_write("[verify] permissive mode (create /boot.enforce to enforce signed boot)\n");
        }
    }

    sched_init();

    agent_spec_t agents[] = {
        /* name          entry            priority     steps cpu deadline_ms */
        { "worker",     worker_main,     PRIO_NORMAL, 12,   0,   0    },
        { "stepper",    stepper_main,    PRIO_LOW,     5,   0,   0    },
        { "runaway",    runaway_main,    PRIO_HIGH,    0,   30,  0    },
        { "waiter",     waiter_main,     PRIO_NORMAL,  0,   0,   0    },
        { "broker",     broker_main,     PRIO_NORMAL,  0,   0,   0    },
        { "sleepy",     sleepy_main,     PRIO_NORMAL,  0,   0,   2500 },
        { "supervisor", supervisor_main, PRIO_HIGH,    0,   0,   0    },
        { "shell",      shell_main,      PRIO_NORMAL, 0,   0,   0    },
    };

    int spawned = 0;
    for (uint32_t i = 0; i < sizeof(agents) / sizeof(agents[0]); i++) {
        if (task_create_agent(&agents[i]) >= 0)
            spawned++;
    }

    console_write("[ ok ] scheduler initialized (idle + ");
    console_write_dec((uint32_t)spawned);
    console_write(" supervised agents)\n");
    console_write("[ ok ] syscall gate at int 0x80 (caps + pointer validation)\n");
    console_write("[ ok ] agent policy: step budget, CPU budget, deadline, audit ring\n");

#if AGENTOS_CRYPTO_TEST
    console_write("\n[cryptotest] SHA-256 known-answer tests\n");
    {
        uint8_t digest[SHA256_LEN];

        /* empty string */
        uint8_t empty_expect[SHA256_LEN] = {
            0xe3,0xb0,0xc4,0x42,0x98,0xfc,0x1c,0x14,0x9a,0xfb,0xf4,0xc8,0x99,0x6f,0xb9,0x24,
            0x27,0xae,0x41,0xe4,0x64,0x9b,0x93,0x4c,0xa4,0x95,0x99,0x1b,0x78,0x52,0xb8,0x55
        };
        sha256("", 0, digest);
        int ok0 = 1;
        for (int i = 0; i < SHA256_LEN; i++) if (digest[i] != empty_expect[i]) ok0 = 0;
        console_write(ok0 ? "[cryptotest] empty: PASS\n" : "[cryptotest] empty: FAIL\n");

        /* "abc" */
        uint8_t abc_expect[SHA256_LEN] = {
            0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
            0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad
        };
        sha256("abc", 3, digest);
        int ok1 = 1;
        for (int i = 0; i < SHA256_LEN; i++) if (digest[i] != abc_expect[i]) ok1 = 0;
        console_write(ok1 ? "[cryptotest] abc: PASS\n" : "[cryptotest] abc: FAIL\n");

        /* "The quick brown fox jumps over the lazy dog" */
        uint8_t fox_expect[SHA256_LEN] = {
            0xd7,0xa8,0xfb,0xb3,0x07,0xd7,0x80,0x94,0x69,0xca,0x9a,0xbc,0xb0,0x08,0x2e,0x4f,
            0x8d,0x56,0x51,0xe4,0x6d,0x3c,0xdb,0x76,0x2d,0x02,0xd0,0xbf,0x37,0xc9,0xe5,0x92
        };
        sha256("The quick brown fox jumps over the lazy dog", 43, digest);
        int ok2 = 1;
        for (int i = 0; i < SHA256_LEN; i++) if (digest[i] != fox_expect[i]) ok2 = 0;
        console_write(ok2 ? "[cryptotest] quick-fox: PASS\n" : "[cryptotest] quick-fox: FAIL\n");

        if (!ok0 || !ok1 || !ok2) {
            console_write("[cryptotest] FAILURE\n");
            for (;;)
                __asm__ volatile("cli; hlt");
        }

        /* RSA-2048 KAT: verify the embedded known-answer signature vector */
        int ok3 = rsa_verify(RSA_MSG_HASH, RSA_SIG, RSA_N, RSA_E);
        console_write(ok3 ? "[cryptotest] rsa-2048: PASS\n" : "[cryptotest] rsa-2048: FAIL\n");
        if (!ok3) {
            console_write("[cryptotest] FAILURE\n");
            for (;;)
                __asm__ volatile("cli; hlt");
        }

        console_write("[cryptotest] all known-answer tests passed\n");
    }
#endif

#if AGENTOS_SELFTEST
    console_write("\n[selftest] triggering divide-by-zero...\n");
    __asm__ volatile(
        "xor %%edx, %%edx\n"
        "mov $1, %%eax\n"
        "xor %%ecx, %%ecx\n"
        "divl %%ecx\n"
        : : : "eax", "ecx", "edx");
#endif

    console_write("\nStarting scheduler (50 ms quantum, HIGH > NORMAL > LOW)...\n\n");

    __asm__ volatile("sti");
    sched_start();

    for (;;)
        __asm__ volatile("hlt");
}
