/* ============================================================
 * AgentOS component supervisor — restartable agents + watchdog policy.
 *
 * A component owns a declarative agent spec and the pid of its current
 * instance. When the instance exits, faults, is watchdog-killed or is
 * force-killed by chaos testing, component_poll() reaps the stale task
 * slot, counts the failure, and either spawns a fresh instance or
 * quarantines the component once its restart limit is exhausted.
 * ============================================================ */
#include "component.h"
#include "audit.h"
#include "console.h"
#include "io.h"
#include "sched.h"

static component_t components[MAX_COMPONENTS];

static int same_name(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b)
            return 0;
        a++;
        b++;
    }
    return *a == *b;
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

static const char *component_state_name(component_state_t state) {
    switch (state) {
        case COMPONENT_REGISTERED:  return "REGISTERED";
        case COMPONENT_RUNNING:     return "RUNNING";
        case COMPONENT_QUARANTINED: return "QUARANTINED";
        default:                    return "UNUSED";
    }
}

void component_init(void) {
    for (int i = 0; i < MAX_COMPONENTS; i++) {
        components[i].state = COMPONENT_UNUSED;
        components[i].pid = -1;
        components[i].restarts = 0;
        components[i].generation = 0;
        components[i].spec.name = 0;
    }
}

int component_register(const component_spec_t *spec) {
    if (!spec || !spec->name || spec->role == 0)
        return -1;

    for (int i = 0; i < MAX_COMPONENTS; i++) {
        component_t *c = &components[i];
        if (c->state != COMPONENT_UNUSED)
            continue;

        c->spec       = *spec;
        c->state      = COMPONENT_REGISTERED;
        c->pid        = -1;
        c->restarts   = 0;
        c->generation = 0;
        return i;
    }
    return -1;
}

/* Spawn one instance. The caller has already reaped any stale slot. */
static int spawn(component_t *c, int restart) {
    int pid = task_create_user(c->spec.name, c->spec.role, PRIO_NORMAL,
                               c->spec.caps, c->spec.tool_mask,
                               c->spec.mem_quota);
    if (pid < 0)
        return -1;

    c->pid = pid;
    c->generation++;
    c->state = COMPONENT_RUNNING;

    if (c->spec.heartbeat_ms)
        sched_set_heartbeat(pid, c->spec.heartbeat_ms);

    audit_log(pid, restart ? AUDIT_COMPONENT_RESTART : AUDIT_COMPONENT_START,
              c->restarts, c->spec.name);
    return pid;
}

int component_start(int index) {
    if (index < 0 || index >= MAX_COMPONENTS)
        return -1;

    component_t *c = &components[index];
    if (c->state != COMPONENT_REGISTERED)
        return -1;

    return spawn(c, 0);
}

void component_start_all(void) {
    for (int i = 0; i < MAX_COMPONENTS; i++) {
        if (components[i].state == COMPONENT_REGISTERED)
            component_start(i);
    }
}

void component_poll(void) {
    for (int i = 0; i < MAX_COMPONENTS; i++) {
        component_t *c = &components[i];
        if (c->state != COMPONENT_RUNNING)
            continue;

        task_t *t = sched_find_pid(c->pid);
        int alive = t &&
                    t->state != TASK_UNUSED &&
                    t->state != TASK_DEAD &&
                    t->state != TASK_KILLED;
        if (alive)
            continue;

        /* Free the stale address space before reusing its frames. */
        sched_reap();

        c->restarts++;

        if (c->restarts > c->spec.restart_limit) {
            c->state = COMPONENT_QUARANTINED;
            c->pid = -1;
            audit_log(-1, AUDIT_COMPONENT_QUARANTINE, c->restarts, c->spec.name);
            console_write("[component] quarantine ");
            console_write(c->spec.name);
            console_write(" after ");
            console_write_dec(c->restarts);
            console_write(" failure(s), limit ");
            console_write_dec(c->spec.restart_limit);
            console_write("\n");
            continue;
        }

        console_write("[component] restart ");
        console_write(c->spec.name);
        console_write(" (");
        console_write_dec(c->restarts);
        console_write("/");
        console_write_dec(c->spec.restart_limit);
        console_write(")\n");

        if (spawn(c, 1) < 0) {
            /* Out of slots/frames: keep RUNNING and retry on the next poll. */
            c->pid = -1;
        }
    }
}

void component_dump(void) {
    uint32_t flags = irq_save();

    console_write("\n[component] name            state         pid  gen  restarts/limit\n");
    for (int i = 0; i < MAX_COMPONENTS; i++) {
        component_t *c = &components[i];
        if (c->state == COMPONENT_UNUSED)
            continue;

        console_write("[component] ");
        write_padded(c->spec.name, 16);
        write_padded(component_state_name(c->state), 14);
        if (c->pid < 0)
            console_write("-");
        else
            console_write_dec((uint32_t)c->pid);
        console_write("    ");
        console_write_dec(c->generation);
        console_write("    ");
        console_write_dec(c->restarts);
        console_write("/");
        console_write_dec(c->spec.restart_limit);
        console_write("\n");
    }
    console_write("\n");

    irq_restore(flags);
}

int component_find_by_name(const char *name) {
    if (!name)
        return -1;
    for (int i = 0; i < MAX_COMPONENTS; i++) {
        if (components[i].state != COMPONENT_UNUSED &&
            same_name(components[i].spec.name, name))
            return i;
    }
    return -1;
}

int component_pid(int index) {
    if (index < 0 || index >= MAX_COMPONENTS)
        return -1;
    return components[index].pid;
}

uint32_t component_restarts(int index) {
    if (index < 0 || index >= MAX_COMPONENTS)
        return 0;
    return components[index].restarts;
}

component_state_t component_state(int index) {
    if (index < 0 || index >= MAX_COMPONENTS)
        return COMPONENT_UNUSED;
    return components[index].state;
}
