/* ============================================================
 * AgentOS audit log — fixed-size ring buffer of agent events.
 *
 * Every lifecycle transition, sleep, tool wait and kill is
 * recorded with a monotonic sequence number and the current
 * PIT tick. The log is the supervisor's evidence trail; it is
 * deliberately allocation-free and safe to write from IRQ or
 * syscall context.
 * ============================================================ */
#include "audit.h"
#include "console.h"
#include "io.h"
#include "myfs.h"
#include "timer.h"

static audit_entry_t entries[AUDIT_SIZE];
static uint32_t      head;    /* next slot to write */
static uint32_t      count;   /* number of valid entries */
static uint32_t      sequence;

static void name_copy(char *dst, const char *src) {
    uint32_t i = 0;
    while (i + 1 < AUDIT_NAME_LEN && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void audit_init(void) {
    uint32_t flags = irq_save();
    head = 0;
    count = 0;
    sequence = 0;
    for (uint32_t i = 0; i < AUDIT_SIZE; i++) {
        entries[i].seq = 0;
        entries[i].tick = 0;
        entries[i].pid = 0;
        entries[i].event = 0;
        entries[i].arg = 0;
        entries[i].name[0] = '\0';
    }
    irq_restore(flags);
}

void audit_log(int pid, audit_event_t ev, uint32_t arg, const char *name) {
    uint32_t flags = irq_save();

    audit_entry_t *e = &entries[head];
    e->seq   = ++sequence;
    e->tick  = timer_ticks();
    e->pid   = pid;
    e->event = (uint32_t)ev;
    e->arg   = arg;
    name_copy(e->name, name);

    head = (head + 1) % AUDIT_SIZE;
    if (count < AUDIT_SIZE)
        count++;

    irq_restore(flags);
}

uint32_t audit_count(void) {
    return count;
}

const audit_entry_t *audit_get(uint32_t index) {
    if (index >= count)
        return 0;
    uint32_t start = (head + AUDIT_SIZE - count) % AUDIT_SIZE;
    return &entries[(start + index) % AUDIT_SIZE];
}

const char *audit_event_name(uint32_t ev) {
    switch (ev) {
        case AUDIT_AGENT_CREATED:   return "CREATED";
        case AUDIT_AGENT_STARTED:   return "STARTED";
        case AUDIT_AGENT_AWAIT:     return "AWAIT_TOOL";
        case AUDIT_AGENT_WAKE:      return "TOOL_DONE";
        case AUDIT_AGENT_SLEEP:     return "SLEEP";
        case AUDIT_AGENT_SLEEP_WAKE:return "SLEEP_WAKE";
        case AUDIT_AGENT_EXIT:      return "EXIT";
        case AUDIT_AGENT_PAUSE:     return "PAUSED";
        case AUDIT_AGENT_RESUME:    return "RESUMED";
        case AUDIT_KILL_STEP_BUDGET:return "KILL_STEP_BUDGET";
        case AUDIT_KILL_CPU_BUDGET: return "KILL_CPU_BUDGET";
        case AUDIT_KILL_TIMEOUT:    return "KILL_TIMEOUT";
        case AUDIT_KILL_REQUEST:    return "KILL_REQUEST";
        case AUDIT_KILL_FAULT:      return "KILL_FAULT";
        case AUDIT_KILL_BAD_POINTER:return "KILL_BAD_POINTER";
        case AUDIT_CAP_DENIED:      return "CAP_DENIED";
        case AUDIT_TOOL_CALL:       return "TOOL_CALL";
        case AUDIT_TOOL_DENIED:     return "TOOL_DENIED";
        case AUDIT_MEM_ALLOC:       return "MEM_ALLOC";
        case AUDIT_MEM_DENIED:      return "MEM_DENIED";
        case AUDIT_KILL_WATCHDOG:   return "KILL_WATCHDOG";
        case AUDIT_COMPONENT_START: return "COMPONENT_START";
        case AUDIT_COMPONENT_RESTART:return "COMPONENT_RESTART";
        case AUDIT_COMPONENT_QUARANTINE:return "COMPONENT_QUARANTINE";
        case AUDIT_AGENT_PRIO:          return "PRIO";
        default:                    return "UNKNOWN";
    }
}

static uint32_t str_len(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

/* ============================================================
 * Durable audit log (Milestone K phase 1)
 *
 * Flushes the in-RAM ring to a MyFS file so the operator can inspect
 * the evidence trail across reboots. The file is rewritten in full on
 * each flush; this keeps semantics simple and journal-safe.
 * ============================================================ */
static char *append_str(char *p, const char *s) {
    while (*s)
        *p++ = *s++;
    return p;
}

static char *append_uint(char *p, uint32_t v) {
    char tmp[10];
    int n = 0;
    if (v == 0)
        tmp[n++] = '0';
    while (v > 0) {
        tmp[n++] = (char)('0' + (uint8_t)(v % 10u));
        v /= 10u;
    }
    while (n > 0)
        *p++ = tmp[--n];
    return p;
}

int audit_persist(const char *path) {
    if (!path)
        return -1;

    /* Rotate bounded: when the log reaches the cap, start a fresh file so it
     * can never fill the 70 KiB per-file limit. */
#define AUDIT_LOG_CAP 61440u   /* 60 KiB: the file currently holds ~8 KB per boot */

    int fd = fs_open(path);
    if (fd < 0) {
        if (fs_create(path) != 0)
            return -2;
        fd = fs_open(path);
    }
    if (fd < 0)
        return -3;

    /* Append mode: the audit log accumulates history across boots, bounded. */
    fs_stat_t st;
    if (fs_stat(path, &st) == 0 && st.size >= AUDIT_LOG_CAP) {
        fs_close(fd);
        fs_unlink(path);
        if (fs_create(path) != 0)
            return -2;
        fd = fs_open(path);
        if (fd < 0)
            return -3;
        fs_seek(fd, 0);
    } else if (fs_stat(path, &st) == 0) {
        fs_seek(fd, st.size);
    } else {
        fs_seek(fd, 0);
    }

    /* divider between boots */
    const char marker[] = "==== audit flush ====\n";
    fs_write(fd, marker, sizeof(marker) - 1);

    char buf[96];
    uint32_t n = audit_count();
    for (uint32_t i = 0; i < n; i++) {
        const audit_entry_t *e = audit_get(i);
        if (!e)
            continue;

        char *p = buf;
        p = append_str(p, "seq=");
        p = append_uint(p, e->seq);
        p = append_str(p, " tick=");
        p = append_uint(p, e->tick);
        p = append_str(p, " pid=");
        p = append_uint(p, (uint32_t)e->pid);
        p = append_str(p, " ev=");
        p = append_str(p, audit_event_name(e->event));
        p = append_str(p, " arg=");
        p = append_uint(p, e->arg);
        p = append_str(p, " name=");
        p = append_str(p, e->name);
        *p++ = '\n';
        *p = '\0';

        uint32_t len = (uint32_t)(p - buf);
        if (fs_write(fd, buf, len) != (int)len) {
            fs_close(fd);
            return -4;
        }
    }

    fs_close(fd);
    return (int)n;
}

void audit_dump(void) {
    uint32_t flags = irq_save();

    console_write("[audit] seq  tick  pid  event              arg   name\n");
    for (uint32_t i = 0; i < count; i++) {
        const audit_entry_t *e = audit_get(i);
        if (!e)
            continue;

        const char *ev = audit_event_name(e->event);
        uint32_t len = str_len(ev);

        console_write("[audit] ");
        console_write_dec(e->seq);
        console_write("    ");
        console_write_dec(e->tick);
        console_write("   ");
        if (e->pid < 0)
            console_write("-");
        else
            console_write_dec((uint32_t)e->pid);
        console_write("   ");
        console_write(ev);
        for (uint32_t pad = len; pad < 20; pad++)
            console_write(" ");
        console_write_dec(e->arg);
        console_write("    ");
        console_write(e->name);
        console_write("\n");
    }
    console_write("[audit] ");
    console_write_dec(count);
    console_write(" event(s) retained\n");

    irq_restore(flags);
}
