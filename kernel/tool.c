/* ============================================================
 * AgentOS tool broker — deterministic, side-effect-free tools.
 *
 * Agents never touch a driver or the kernel directly: they ask the
 * broker for a tool id, the syscall gate checks CAP_TOOL and the
 * per-agent tool_mask, and only then is the tool executed.
 * ============================================================ */
#include "tool.h"
#include "myfs.h"
#include "paging.h"

/* Brokered file I/O for ring3 agents. The agent passes a pointer to a
 * request struct in its own address space; the kernel validates every
 * field against the caller's page directory (it *is* active during the
 * syscall), so an agent can only ever touch its own memory. */
#define FILE_TOOL_MAX_LEN 4096u

typedef struct {
    uint32_t path;   /* user VA of a NUL-terminated path string */
    uint32_t buf;    /* user VA of the data buffer               */
    uint32_t len;    /* bytes to read/write (cap: FILE_TOOL_MAX_LEN) */
} file_req_t;

#define TOOL_FILE_READ   10u
#define TOOL_FILE_WRITE  11u

static int do_file_read(uint32_t a) {
    if (!paging_user_range_ok(a, sizeof(file_req_t)))
        return -1;
    const file_req_t *req = (const file_req_t *)a;

    if (!paging_user_str_ok((const char *)req->path, 256))
        return -1;
    if (req->len == 0 || req->len > FILE_TOOL_MAX_LEN)
        return -1;
    if (!paging_user_range_ok(req->buf, req->len))
        return -1;

    int fd = fs_open((const char *)req->path);   /* agent PD is active */
    if (fd < 0)
        return -1;
    int n = fs_read(fd, (void *)req->buf, req->len);
    fs_close(fd);
    return n;
}

static int do_file_write(uint32_t a) {
    if (!paging_user_range_ok(a, sizeof(file_req_t)))
        return -1;
    const file_req_t *req = (const file_req_t *)a;

    if (!paging_user_str_ok((const char *)req->path, 256))
        return -1;
    if (req->len == 0 || req->len > FILE_TOOL_MAX_LEN)
        return -1;
    if (!paging_user_range_ok(req->buf, req->len))
        return -1;

    const char *path = (const char *)req->path;

    /* fresh-file semantics so boots are idempotent */
    fs_stat_t st;
    if (fs_stat(path, &st) == 0)
        fs_unlink(path);
    if (fs_create(path) != 0)           /* /system/ refused here */
        return -1;

    int fd = fs_open(path);
    if (fd < 0)
        return -1;
    int n = fs_write(fd, (const void *)req->buf, req->len);
    fs_close(fd);
    return n;
}

int tool_call(uint32_t tool_id, uint32_t arg) {
    switch (tool_id) {
        case 1:
            return (int)(arg * 2u + 1u);
        case 2:
            return (int)(arg ^ 0x5A5Au);
        case TOOL_FILE_READ:
            return do_file_read(arg);
        case TOOL_FILE_WRITE:
            return do_file_write(arg);
        default:
            return -1;
    }
}
