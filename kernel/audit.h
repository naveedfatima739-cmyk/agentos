#ifndef AGENTOS_AUDIT_H
#define AGENTOS_AUDIT_H

#include <stdint.h>

#define AUDIT_NAME_LEN 16
#define AUDIT_SIZE     256

typedef enum {
    AUDIT_AGENT_CREATED = 1,
    AUDIT_AGENT_STARTED,
    AUDIT_AGENT_AWAIT,
    AUDIT_AGENT_WAKE,
    AUDIT_AGENT_SLEEP,
    AUDIT_AGENT_SLEEP_WAKE,
    AUDIT_AGENT_EXIT,
    AUDIT_AGENT_PAUSE,
    AUDIT_AGENT_RESUME,
    AUDIT_KILL_STEP_BUDGET,
    AUDIT_KILL_CPU_BUDGET,
    AUDIT_KILL_TIMEOUT,
    AUDIT_KILL_REQUEST,
    AUDIT_KILL_FAULT,
    AUDIT_KILL_BAD_POINTER,
    AUDIT_CAP_DENIED,
    AUDIT_TOOL_CALL,
    AUDIT_TOOL_DENIED,
    AUDIT_MEM_ALLOC,
    AUDIT_MEM_DENIED,
    AUDIT_KILL_WATCHDOG,
    AUDIT_COMPONENT_START,
    AUDIT_COMPONENT_RESTART,
    AUDIT_COMPONENT_QUARANTINE,
    AUDIT_AGENT_PRIO
} audit_event_t;

typedef struct {
    uint32_t seq;
    uint32_t tick;
    int32_t  pid;
    uint32_t event;
    uint32_t arg;
    char     name[AUDIT_NAME_LEN];
} audit_entry_t;

void     audit_init(void);
void     audit_log(int pid, audit_event_t ev, uint32_t arg, const char *name);

uint32_t audit_count(void);
const audit_entry_t *audit_get(uint32_t index);

/* Persist the current audit ring to a MyFS file (overwrite).
 * Returns the number of events written, or <0 on error. */
int audit_persist(const char *path);

void        audit_dump(void);
const char *audit_event_name(uint32_t ev);

#endif
