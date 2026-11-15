#ifndef AGENTOS_COMPONENT_H
#define AGENTOS_COMPONENT_H

#include <stdint.h>

#define MAX_COMPONENTS 6

typedef enum {
    COMPONENT_UNUSED = 0,
    COMPONENT_REGISTERED,
    COMPONENT_RUNNING,
    COMPONENT_QUARANTINED
} component_state_t;

/* A restartable agent definition. The component table is separate from
 * the task table, so a dead task slot can be reused by a fresh instance. */
typedef struct {
    const char *name;
    uint32_t    role;          /* ring3 image role */
    uint32_t    caps;          /* capability bits */
    uint32_t    tool_mask;     /* per-agent tool namespace */
    uint32_t    mem_quota;     /* heap pages, 0 = none */
    uint32_t    restart_limit; /* restarts allowed before quarantine */
    uint32_t    heartbeat_ms;  /* watchdog interval, 0 = disabled */
} component_spec_t;

typedef struct {
    component_spec_t  spec;
    component_state_t state;
    int               pid;
    uint32_t          restarts;
    uint32_t          generation;
} component_t;

void component_init(void);

/* Returns the component index, or -1 when the table is full. */
int  component_register(const component_spec_t *spec);

/* Spawn the first instance. Returns pid or -1. */
int  component_start(int index);
void component_start_all(void);

/* Detect dead/killed instances and apply restart/quarantine policy. */
void component_poll(void);

void component_dump(void);

int  component_find_by_name(const char *name);
int  component_pid(int index);
uint32_t component_restarts(int index);
component_state_t component_state(int index);

#endif
