/* ============================================================
 * AgentOS shell — minimal interactive console task.
 *
 * Milestone M phase 3: echo input, line editing, built-ins.
 * Milestone N phase 1: filesystem built-ins backed by MyFS.
 * Milestone P phase 1: live agent administration (pause/resume/kill),
 *                      audit observability, sync.
 * Milestone R phase 1: file management (touch/cp/mv/>>), spawnable
 *                      supervised ring3 agents, A/B update status.
 *
 * Reads from the COM1 RX ring (console_getc_nb); non-blocking polls
 * with sys_sleep(10) between empties so shell does not starve others.
 * ============================================================ */
#include "shell.h"
#include "console.h"
#include "frame.h"
#include "myfs.h"
#include "sched.h"
#include "syscall.h"
#include "audit.h"
#include "caps.h"
#include "slot.h"
#include "klog.h"
#include "timer.h"
#include "verify.h"
#include "verify_signed.h"
#include "smp.h"

#define LINE_CAP  96
#define ARGV_MAX  16

static char line[LINE_CAP];
static int  line_len;

static void k_strcpy_local(char *d, const char *s) {
    while ((*d++ = *s++))
        ;
}

static int k_strcmp_local(const char *a, const char *b) {
    while (*a && (*a == *b)) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

/* Parse a small non-negative decimal integer. Returns -1 on garbage. */
static int k_atoi(const char *s) {
    if (!s || !*s)
        return -1;
    int v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10 + (*p - '0');
        if (v > 100000)
            return -1;
    }
    return v;
}

/* Split a command line into tokens (in place). Returns argc. */
static int tokenise(char *s, char **argv, int max_args) {
    int argc = 0;
    char *p = s;

    while (*p && argc < max_args - 1) {
        while (*p == ' ')
            p++;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ')
            p++;
        if (*p == ' ')
            *p++ = '\0';
    }
    argv[argc] = 0;
    return argc;
}

/* Find a redirect operator (">" or ">>") in argv; returns its index or -1. */
static int find_redirect(char **argv, int argc) {
    for (int i = 0; i < argc; i++) {
        if (k_strcmp_local(argv[i], ">") == 0)
            return i;
        if (k_strcmp_local(argv[i], ">>") == 0)
            return i;
    }
    return -1;
}

static void print_help(void) {
    console_write("AgentOS shell commands:\n");
    console_write("  help        - this list\n");
    console_write("  ps          - dump the agent table\n");
    console_write("  mem         - frame allocator usage\n");
    console_write("  ls [path]   - list directory (default /)\n");
    console_write("  cat <file>  - print file contents\n");
    console_write("  echo X > Y  - write X into file Y (create/overwrite)\n");
    console_write("  echo X >> Y - append X to file Y (create if missing)\n");
    console_write("  rm <file>   - delete file\n");
    console_write("  touch <f>   - create empty file\n");
    console_write("  cp <s> <d>  - copy file\n");
    console_write("  mv <s> <d>  - move/rename file\n");
    console_write("  spawn <r>   - launch a supervised ring3 agent (1,2,3,5,10)\n");
    console_write("  update status - A/B slot + verify status\n");
    console_write("  dmesg [n]   - last n bytes of the kernel log (default 1024)\n");
    console_write("  fsck        - read-only MyFS consistency audit\n");
    console_write("  stat <f>    - inode/type/size/blocks of a file or dir\n");
    console_write("  uptime      - seconds and ticks since boot\n");
    console_write("  smp         - CPU count, APIC ids and per-CPU ticks\n");
    console_write("  inspect <pid> - deep per-agent view (caps, tools, budgets)\n");
    console_write("  prio <pid> <low|normal|high> - live re-prioritization\n");
    console_write("  verify      - read-only boot-chain integrity report\n");
    console_write("  fsinfo      - volume geometry (device, version, sizes)\n");
    console_write("  hexdump <f> [n] - dump first n bytes of file (default 128)\n");
    console_write("  audit-save  - flush the audit ring to /audit.log\n");
    console_write("  pause <pid> - pause an agent (supervision may differ)\n");
    console_write("  resume <pid>- resume a paused agent\n");
    console_write("  kill <pid>  - kill an agent (components restart)\n");
    console_write("  audit [n]   - last n audit events (default 12, max 32)\n");
    console_write("  sync        - commit the filesystem to disk\n");
    console_write("  whoami      - what am I running on\n");
    console_write("  halt        - stop the machine\n");
}

static void cmd_ls(const char *path) {
    if (!path)
        path = "/";

    fs_stat_t st;
    uint32_t i = 0;
    int printed = 0;

    for (;;) {
        char name[MYFS_MAX_NAME + 1];
        if (fs_readdir(path, i, name, sizeof(name), &st) != 0)
            break;

        console_write((st.type == 2) ? "[dir ] " : "[file] ");
        console_write(name);
        console_write("  ");
        console_write_dec(st.size);
        if (st.type == 2)
            console_write("/");
        console_write("\n");
        printed = 1;
        i++;
    }

    if (!printed)
        console_write("(empty or not a directory)\n");
}

static void cmd_cat(const char *path) {
    if (!path) {
        console_write("usage: cat <file>\n");
        return;
    }

    int fd = fs_open(path);
    if (fd < 0) {
        console_write("cat: cannot open ");
        console_write(path);
        console_write("\n");
        return;
    }

    char buf[128];
    for (;;) {
        int n = fs_read(fd, buf, sizeof(buf) - 1);
        if (n <= 0)
            break;
        buf[n] = '\0';
        console_write(buf);
    }

    fs_close(fd);
}

static void cmd_rm(const char *path) {
    if (!path) {
        console_write("usage: rm <file>\n");
        return;
    }

    if (fs_unlink(path) != 0) {
        console_write("rm: unlink failed\n");
        return;
    }
    console_write("removed ");
    console_write(path);
    console_write("\n");
}

/* Parse a pid argument, enforcing the shell-side guards.
 * Returns the pid, or -1 after printing the reason. */
static int operator_pid(const char *arg, const char *verb) {
    int pid = k_atoi(arg ? arg : "");
    if (pid < 0) {
        console_write("usage: ");
        console_write(verb);
        console_write(" <pid>\n");
        return -1;
    }
    if (pid == 1) {
        console_write("refuse: the idle task must stay runnable\n");
        return -1;
    }
    return pid;
}

static void cmd_pause(const char *arg) {
    int pid = operator_pid(arg, "pause");
    if (pid < 0)
        return;
    if (agent_pause(pid) == 0) {
        console_write("pid ");
        console_write_dec((uint32_t)pid);
        console_write(" paused\n");
    } else {
        console_write("no such agent (or already dead)\n");
    }
}

static void cmd_resume(const char *arg) {
    int pid = operator_pid(arg, "resume");
    if (pid < 0)
        return;
    if (agent_resume(pid) == 0) {
        console_write("pid ");
        console_write_dec((uint32_t)pid);
        console_write(" resumed\n");
    } else {
        console_write("pid is not paused\n");
    }
}

static void cmd_kill(const char *arg) {
    int pid = operator_pid(arg, "kill");
    if (pid < 0)
        return;
    if (agent_kill_pid(pid, AUDIT_KILL_REQUEST, 0xBEEF) == 0) {
        console_write("pid ");
        console_write_dec((uint32_t)pid);
        console_write(" killed (a supervised component will restart)\n");
    } else {
        console_write("no such agent (or already dead)\n");
    }
}

static void cmd_audit(const char *arg) {
    int n = 12;
    if (arg) {
        int v = k_atoi(arg);
        if (v <= 0) {
            console_write("usage: audit [n]  (1..32)\n");
            return;
        }
        n = (v > 32) ? 32 : v;
    }

    uint32_t total = audit_count();
    if (total == 0) {
        console_write("(audit ring empty)\n");
        return;
    }

    uint32_t start = (total > (uint32_t)n) ? total - (uint32_t)n : 0;
    for (uint32_t i = start; i < total; i++) {
        const audit_entry_t *e = audit_get(i);
        if (!e)
            continue;
        console_write("[audit] seq=");
        console_write_dec(e->seq);
        console_write(" tick=");
        console_write_dec(e->tick);
        console_write(" pid=");
        console_write_dec((uint32_t)e->pid);
        console_write(" ");
        console_write(audit_event_name(e->event));
        console_write(" arg=");
        console_write_hex(e->arg);
        console_write(" ");
        console_write(e->name);
        console_write("\n");
    }
}

/* Read-only boot-chain integrity readout. */
static void cmd_verify(void) {
    uint32_t img  = verify_compute();
    uint32_t base = verify_read_baseline();

    console_write("[verify] image hash       ");
    console_write_hex(img);
    console_write("\n[verify] /boot.verify     ");
    if (base == 0)
        console_write("none");
    else
        console_write_hex(base);
    console_write("\n[verify] match            ");
    if (base == 0)
        console_write("no baseline yet");
    else if (base == img)
        console_write("yes");
    else
        console_write("MISMATCH");
    console_write("\n[verify] enforced         ");
    {
        fs_stat_t st;
        console_write(fs_stat("/boot.enforce", &st) == 0 ? "yes" : "no");
    }
    console_write("\n[verify] signature        ");
    {
        int rc = verify_signed_image();
        if (rc == 0)
            console_write("integrity OK");
        else if (rc == -2)
            console_write("unsigned build");
        else
            console_write("MISMATCH");
    }
    console_write("\n");
}

static void cmd_sync(void) {
    fs_commit();
    console_write("[sync] filesystem committed\n");
}

static void cmd_fsinfo(void) {
    fs_volume_info();
}

static void hex_byte(uint8_t b) {
    static const char hex[] = "0123456789abcdef";
    console_putc(hex[b >> 4]);
    console_putc(hex[b & 0xF]);
}

static void cmd_hexdump(const char *path, const char *arg) {
    if (!path) {
        console_write("usage: hexdump <file> [bytes 1..1024]\n");
        return;
    }
    int limit = 128;
    if (arg) {
        int v = k_atoi(arg);
        if (v <= 0) {
            console_write("usage: hexdump <file> [bytes 1..1024]\n");
            return;
        }
        limit = (v > 1024) ? 1024 : v;
    }

    int fd = fs_open(path);
    if (fd < 0) {
        console_write("hexdump: cannot open ");
        console_write(path);
        console_write("\n");
        return;
    }

    uint8_t buf[16];
    uint32_t off = 0;
    for (;;) {
        int n = fs_read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        if ((int)off >= limit)
            break;

        int chunk = n;
        if ((int)off + chunk > limit)
            chunk = limit - (int)off;

        char o[9];
        uint32_t v = off;
        for (int i = 7; i >= 0; i--) {
            o[i] = "0123456789abcdef"[v & 0xF];
            v >>= 4;
        }
        o[8] = '\0';
        console_write(o);
        console_write("  ");

        for (int i = 0; i < 16; i++) {
            if (i < chunk)
                hex_byte(buf[i]);
            else
                console_putc(' ');
            console_putc(' ');
        }

        console_write(" |");
        for (int i = 0; i < chunk; i++) {
            char c = (char)buf[i];
            console_putc((c >= 32 && c < 127) ? c : '.');
        }
        console_write("|\n");

        off += (uint32_t)chunk;
        if (chunk < (int)sizeof(buf))
            break;
    }

    fs_close(fd);
}

static void cmd_audit_save(void) {
    int n = audit_persist("/audit.log");
    if (n < 0) {
        console_write("audit-save: FAILED (cannot write /audit.log)\n");
        return;
    }
    console_write("[audit-save] wrote ");
    console_write_dec((uint32_t)n);
    console_write(" event(s) to /audit.log\n");
}

static void print_caps(uint32_t caps) {
    static const struct { uint32_t bit; const char *name; } names[] = {
        { CAP_CONSOLE, "CONSOLE" }, { CAP_SLEEP, "SLEEP" }, { CAP_TOOL, "TOOL" },
        { CAP_MEMORY, "MEMORY" },   { CAP_ADMIN, "ADMIN" }, { CAP_HEARTBEAT, "HEARTBEAT" },
    };
    console_write_hex(caps);
    console_write(" ");
    int any = 0;
    for (uint32_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (caps & names[i].bit) {
            if (any)
                console_putc('|');
            console_write(names[i].name);
            any = 1;
        }
    }
    if (!any)
        console_write("(none)");
    console_write("\n");
}

static void cmd_inspect(const char *arg) {
    int pid = k_atoi(arg ? arg : "");
    if (pid < 0) {
        console_write("usage: inspect <pid>\n");
        return;
    }

    task_t *t = sched_find_pid(pid);
    if (!t || t->state == TASK_UNUSED || t->state == TASK_DEAD || t->state == TASK_KILLED) {
        console_write("inspect: no such live agent\n");
        return;
    }

    console_write("[inspect] pid=");
    console_write_dec((uint32_t)pid);
    console_write(" name=");
    console_write(t->name);
    console_write(" state=");
    console_write(task_state_name(t->state));
    console_write(" prio=");
    console_write(task_priority_name(t->priority));
    console_write("\n[inspect] caps=");
    print_caps(t->caps);
    console_write("[inspect] tool_mask=");
    console_write_hex(t->tool_mask);
    console_write(t->user ? " user=ring3" : " user=kernel");
    console_write(" quota=");
    console_write_dec(t->mem_page_quota);
    console_write(" used=");
    console_write_dec(t->mem_pages_used);
    console_write("\n[inspect] steps=");
    console_write_dec(t->steps_used);
    console_write(" cpu_budget=");
    console_write_dec(t->cpu_budget_ticks);
    console_write(" deadline=");
    console_write_dec(t->deadline_tick);
    console_write(" wait_ticks=");
    console_write_dec(t->wait_ticks);
    console_write("\n[inspect] switches=");
    console_write_dec(t->switches);
    console_write(" ticks=");
    console_write_dec(t->ticks);
    console_write(" wake=");
    console_write_dec(t->wake_tick);
    console_write(" heartbeat=");
    console_write_dec(t->heartbeat_interval);
    console_write("\n");
}

static void cmd_prio(const char *arg, const char *arg2) {
    int pid = k_atoi(arg ? arg : "");
    int p = -1;
    if (arg2) {
        if (k_strcmp_local(arg2, "low") == 0)
            p = PRIO_LOW;
        else if (k_strcmp_local(arg2, "normal") == 0)
            p = PRIO_NORMAL;
        else if (k_strcmp_local(arg2, "high") == 0)
            p = PRIO_HIGH;
    }
    if (pid < 0 || p < 0) {
        console_write("usage: prio <pid> <low|normal|high>\n");
        return;
    }
    if (pid == 1) {
        console_write("refuse: the idle task must stay runnable\n");
        return;
    }
    if (agent_set_priority(pid, p) == 0) {
        console_write("pid ");
        console_write_dec((uint32_t)pid);
        console_write(" priority set to ");
        console_write(arg2);
        console_write("\n");
    } else {
        console_write("no such agent (or dead)\n");
    }
}

static void cmd_dmesg(const char *arg) {
    uint32_t tail = 1024;
    if (arg) {
        int v = k_atoi(arg);
        if (v <= 0) {
            console_write("usage: dmesg [bytes 1..32768]\n");
            return;
        }
        tail = (uint32_t)((v > 32768) ? 32768 : v);
    }

    console_write("[dmesg] last ");
    console_write_dec(tail);
    console_write(" bytes of the kernel log:\n");
    klog_dump(tail);
    console_write("\n[dmesg] end\n");
}

static void cmd_fsck(void) {
    fs_fsck();   /* prints its own full report */
}

static void cmd_stat(const char *path) {
    if (!path) {
        console_write("usage: stat <file-or-dir>\n");
        return;
    }
    fs_stat_t st;
    if (fs_stat(path, &st) != 0) {
        console_write("stat: cannot stat ");
        console_write(path);
        console_write("\n");
        return;
    }
    console_write("[stat] inode=");
    console_write_dec(st.ino);
    console_write(" type=");
    console_write(st.type == 2 ? "dir" : "file");
    console_write(" size=");
    console_write_dec(st.size);
    console_write(" blocks=");
    console_write_dec(st.blocks);
    console_write("\n");
}

static void cmd_uptime(void) {
    uint32_t t = timer_ticks();
    console_write("[uptime] ");
    console_write_dec(t / 100);
    console_write("s (");
    console_write_dec(t);
    console_write(" ticks)\n");
}

static void cmd_smp(void) {
    console_write("[smp] ");
    console_write_dec(smp_cpu_count());
    console_write(" CPU(s) detected, ");
    console_write_dec(smp_online_count());
    console_write(" online\n");
    for (uint32_t i = 0; i < smp_cpu_count(); i++) {
        const smp_cpu_t *c = smp_cpu_info(i);
        if (!c)
            break;
        console_write("  cpu");
        console_write_dec(i);
        console_write("  id=");
        console_write_dec(c->lapic_id);
        console_write("  ");
        console_write(c->online ? "online " : "offline");
        console_write("  ticks=");
        console_write_dec(c->ticks);
        console_write("  work=");
        console_write_dec(c->work);
        console_write("\n");
    }
}

static void cmd_touch(const char *path) {
    if (!path) {
        console_write("usage: touch <file>\n");
        return;
    }
    fs_stat_t st;
    if (fs_stat(path, &st) == 0) {
        console_write("exists ");
        console_write(path);
        console_write("\n");
        return;
    }
    if (fs_create(path) != 0) {
        console_write("touch: cannot create ");
        console_write(path);
        console_write("\n");
        return;
    }
    console_write("touched ");
    console_write(path);
    console_write("\n");
}

/* Copy src -> dst with fresh-file semantics. Returns bytes copied,
 * or a negative error code. */
static int copy_file(const char *src, const char *dst) {
    int fd = fs_open(src);
    if (fd < 0)
        return -1;

    fs_stat_t st;
    if (fs_stat(dst, &st) == 0)
        fs_unlink(dst);
    if (fs_create(dst) != 0) {
        fs_close(fd);
        return -2;
    }

    int out = fs_open(dst);
    if (out < 0) {
        fs_close(fd);
        return -2;
    }

    uint8_t buf[512];
    int total = 0;
    for (;;) {
        int n = fs_read(fd, buf, sizeof(buf));
        if (n <= 0)
            break;
        int w = fs_write(out, buf, (uint32_t)n);
        if (w != n) {
            fs_close(fd);
            fs_close(out);
            return -3;
        }
        total += n;
    }

    fs_close(fd);
    fs_close(out);
    return total;
}

static void cmd_cp(const char *src, const char *dst) {
    if (!src || !dst) {
        console_write("usage: cp <src> <dst>\n");
        return;
    }
    if (k_strcmp_local(src, dst) == 0) {
        console_write("cp: source and destination are the same\n");
        return;
    }
    int n = copy_file(src, dst);
    if (n < 0) {
        console_write(n == -1 ? "cp: cannot open source\n"
                              : "cp: cannot create destination\n");
        return;
    }
    console_write("copied ");
    console_write_dec((uint32_t)n);
    console_write(" bytes from ");
    console_write(src);
    console_write(" to ");
    console_write(dst);
    console_write("\n");
}

static void cmd_mv(const char *src, const char *dst) {
    if (!src || !dst) {
        console_write("usage: mv <src> <dst>\n");
        return;
    }
    if (k_strcmp_local(src, dst) == 0) {
        console_write("mv: source and destination are the same\n");
        return;
    }
    int n = copy_file(src, dst);
    if (n < 0) {
        console_write(n == -1 ? "mv: cannot open source\n"
                              : "mv: cannot create destination\n");
        return;
    }
    if (fs_unlink(src) == 0) {
        console_write("moved ");
        console_write_dec((uint32_t)n);
        console_write(" bytes (");
        console_write(src);
        console_write(" -> ");
        console_write(dst);
        console_write(")\n");
    } else {
        console_write("copied ");
        console_write_dec((uint32_t)n);
        console_write(" bytes, but source cannot be removed (read-only?)\n");
    }
}

static void cmd_spawn(const char *arg) {
    int role = k_atoi(arg ? arg : "");
    if (role < 1) {
        console_write("usage: spawn <role>\nroles: 1=ring3-a 2=ring3-b 3=rogue-mem 5=allocator 10=window2\n");
        return;
    }

    uint32_t caps, tools = 0, quota = 0;
    const char *name;

    switch (role) {
        case 1:  name = "ring3-a";  caps = CAP_CONSOLE | CAP_SLEEP | CAP_TOOL; tools = 1u << 1; break;
        case 2:  name = "ring3-b";  caps = CAP_CONSOLE | CAP_SLEEP; break;
        case 3:  name = "rogue-mem";caps = CAP_CONSOLE; break;
        case 5:  name = "allocator";caps = CAP_CONSOLE | CAP_MEMORY; quota = 2; break;
        case 10: name = "window2";  caps = CAP_CONSOLE | CAP_MEMORY; quota = 250; break;
        default:
            console_write("unknown role (roles: 1, 2, 3, 5, 10)\n");
            return;
    }

    int pid = task_create_user(name, (uint32_t)role, PRIO_NORMAL, caps, tools, quota);
    if (pid < 0) {
        console_write("spawn: supervisor refused (table full?)\n");
        return;
    }
    console_write("spawned ");
    console_write(name);
    console_write(" pid=");
    console_write_dec((uint32_t)pid);
    console_write(" (supervised)\n");
}

static void cmd_update(const char *arg) {
    if (arg && k_strcmp_local(arg, "status") != 0) {
        console_write("usage: update status\n");
        return;
    }

    console_write("[update] active slot    ");
    console_putc((char)slot_active());
    console_write("\n");

    console_write("[update] verify slot-a  ");
    console_write(slot_verify('a') == 0 ? "PASS\n" : "MISMATCH/UNAVAILABLE\n");

    console_write("[update] verify slot-b  ");
    console_write(slot_verify('b') == 0 ? "PASS\n" : "MISMATCH/UNAVAILABLE\n");
}

static void cmd_echo(char **argv, int argc) {
    int red = find_redirect(argv, argc);

    if (red < 0) {
        /* plain echo */
        for (int i = 1; i < argc; i++) {
            if (i > 1)
                console_putc(' ');
            console_write(argv[i]);
        }
        console_write("\n");
        return;
    }

    if (red < 2 || red >= argc - 1) {
        console_write("usage: echo TEXT > FILE   (or >> FILE to append)\n");
        return;
    }

    const char *op   = argv[red];
    const char *path = argv[red + 1];
    int         append = (op[0] == '>' && op[1] == '>');

    char buf[LINE_CAP];
    char *p = buf;
    for (int i = 1; i < red; i++) {
        if (i > 1)
            *p++ = ' ';
        k_strcpy_local(p, argv[i]);
        while (*p)
            p++;
    }
    *p++ = '\n';
    *p = '\0';

    uint32_t len = (uint32_t)(p - buf);

    if (append) {
        /* create if missing, then seek to end and write */
        fs_stat_t st;
        if (fs_stat(path, &st) != 0) {
            if (fs_create(path) != 0) {
                console_write("echo: cannot create ");
                console_write(path);
                console_write("\n");
                return;
            }
            st.size = 0;
        }
        int fd = fs_open(path);
        if (fd < 0) {
            console_write("echo: cannot open ");
            console_write(path);
            console_write("\n");
            return;
        }
        fs_seek(fd, st.size);
        if (fs_write(fd, buf, len) != (int)len) {
            fs_close(fd);
            console_write("echo: write failed\n");
            return;
        }
        fs_close(fd);
        console_write("appended ");
        console_write_dec(len);
        console_write(" bytes to ");
        console_write(path);
        console_write("\n");
        return;
    }

    /* always start fresh so we never leave stale tail bytes */
    fs_stat_t st;
    if (fs_stat(path, &st) == 0)
        fs_unlink(path);
    if (fs_create(path) != 0) {
        console_write("echo: cannot create ");
        console_write(path);
        console_write("\n");
        return;
    }

    int fd = fs_open(path);
    if (fd < 0 || fs_write(fd, buf, len) != (int)len) {
        if (fd >= 0)
            fs_close(fd);
        console_write("echo: write failed\n");
        return;
    }
    fs_close(fd);

    console_write("wrote ");
    console_write_dec(len);
    console_write(" bytes to ");
    console_write(path);
    console_write("\n");
}

static void run_command(char *cmd) {
    if (cmd[0] == '\0')
        return;

    char *argv[ARGV_MAX];
    int argc = tokenise(cmd, argv, ARGV_MAX);
    if (argc == 0)
        return;

    if (k_strcmp_local(argv[0], "help") == 0) {
        print_help();
        return;
    }
    if (k_strcmp_local(argv[0], "ps") == 0) {
        agent_dump();
        return;
    }
    if (k_strcmp_local(argv[0], "mem") == 0) {
        console_write("[mem] frames used=");
        console_write_dec(frame_used());
        console_write(" total=");
        console_write_dec(frame_total());
        console_write("\n");
        return;
    }
    if (k_strcmp_local(argv[0], "ls") == 0) {
        cmd_ls((argc >= 2) ? argv[1] : "/");
        return;
    }
    if (k_strcmp_local(argv[0], "cat") == 0) {
        cmd_cat((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "rm") == 0) {
        cmd_rm((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "pause") == 0) {
        cmd_pause((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "resume") == 0) {
        cmd_resume((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "kill") == 0) {
        cmd_kill((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "audit") == 0) {
        cmd_audit((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "sync") == 0) {
        cmd_sync();
        return;
    }
    if (k_strcmp_local(argv[0], "touch") == 0) {
        cmd_touch((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "cp") == 0) {
        cmd_cp((argc >= 3) ? argv[1] : 0, (argc >= 3) ? argv[2] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "mv") == 0) {
        cmd_mv((argc >= 3) ? argv[1] : 0, (argc >= 3) ? argv[2] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "spawn") == 0) {
        cmd_spawn((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "update") == 0) {
        cmd_update((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "dmesg") == 0) {
        cmd_dmesg((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "fsck") == 0) {
        cmd_fsck();
        return;
    }
    if (k_strcmp_local(argv[0], "stat") == 0) {
        cmd_stat((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "uptime") == 0) {
        cmd_uptime();
        return;
    }
    if (k_strcmp_local(argv[0], "smp") == 0) {
        cmd_smp();
        return;
    }
    if (k_strcmp_local(argv[0], "inspect") == 0) {
        cmd_inspect((argc >= 2) ? argv[1] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "prio") == 0) {
        cmd_prio((argc >= 3) ? argv[1] : 0, (argc >= 3) ? argv[2] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "verify") == 0) {
        cmd_verify();
        return;
    }
    if (k_strcmp_local(argv[0], "fsinfo") == 0) {
        cmd_fsinfo();
        return;
    }
    if (k_strcmp_local(argv[0], "hexdump") == 0) {
        cmd_hexdump((argc >= 2) ? argv[1] : 0, (argc >= 3) ? argv[2] : 0);
        return;
    }
    if (k_strcmp_local(argv[0], "audit-save") == 0) {
        cmd_audit_save();
        return;
    }
    if (k_strcmp_local(argv[0], "echo") == 0) {
        cmd_echo(argv, argc);
        return;
    }
    if (k_strcmp_local(argv[0], "whoami") == 0) {
        console_write("AgentOS shell — interactive console v10\n");
        return;
    }
    if (k_strcmp_local(argv[0], "halt") == 0) {
        sys_halt();
        /* does not return */
        return;
    }

    console_write("unknown command: ");
    console_write(argv[0]);
    console_write("\n(type 'help')\n");
}

void shell_main(void) {
    console_write("\nAgentOS shell v10 — interactive console\n");
    console_write("(type 'help' to list commands)\n");

    for (;;) {
        console_write("agentos> ");
        line_len = 0;

        for (;;) {
            int c = console_getc_nb();

            if (c < 0) {
                sys_sleep(10);      /* idle poll */
                continue;
            }

            if (c == '\n' || c == '\r') {
                console_write("\n");
                line[line_len] = '\0';
                break;
            }

            if (c == 0x7F || c == 0x08) {  /* DEL / backspace */
                if (line_len > 0) {
                    line_len--;
                    console_write("\b \b");
                }
                continue;
            }

            /* echo the typed character */
            console_putc((char)c);

            if (line_len < LINE_CAP - 1)
                line[line_len++] = (char)c;
            else
                console_putc('\a'); /* bell: line full */
        }

        run_command(line);
    }
}
