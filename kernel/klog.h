#ifndef AGENTOS_KLOG_H
#define AGENTOS_KLOG_H

#include <stdint.h>

/* Bounded kernel log — last ~32 KiB of everything console_write prints. */
void     klog_write(const char *s);             /* append a string          */
void     klog_push_byte(char c);                /* append one byte          */
void     klog_dump(uint32_t tail_bytes);        /* write tail to console    */

#endif
