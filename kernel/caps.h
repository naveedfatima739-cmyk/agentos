#ifndef AGENTOS_CAPS_H
#define AGENTOS_CAPS_H

/* Capabilities are coarse permission bits checked at the syscall gate.
 * Tool ids are a separate per-agent namespace bitmask (tool_mask). */
#define CAP_CONSOLE   (1u << 0)
#define CAP_SLEEP     (1u << 1)
#define CAP_TOOL      (1u << 2)
#define CAP_MEMORY    (1u << 3)
#define CAP_ADMIN     (1u << 4)
#define CAP_HEARTBEAT (1u << 5)
#define CAP_ALL       0xFFFFFFFFu

#endif
