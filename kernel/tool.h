#ifndef AGENTOS_TOOL_H
#define AGENTOS_TOOL_H

#include <stdint.h>

/* Tool broker. Only ids present in the caller's tool_mask reach here. */
int tool_call(uint32_t tool_id, uint32_t arg);

#endif
