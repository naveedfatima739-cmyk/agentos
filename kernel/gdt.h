#ifndef AGENTOS_GDT_H
#define AGENTOS_GDT_H

#include <stdint.h>

#define GDT_KERNEL_CODE 0x08
#define GDT_KERNEL_DATA 0x10
#define GDT_USER_CODE   0x1B   /* index 3, RPL 3 */
#define GDT_USER_DATA   0x23   /* index 4, RPL 3 */
#define GDT_TSS         0x28   /* index 5 */

void gdt_init(void);
void tss_set_esp0(uint32_t esp0);
uint32_t tss_get_esp0(void);

#endif
