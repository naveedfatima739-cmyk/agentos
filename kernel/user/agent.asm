; ============================================================
; AgentOS ring3 test agent
;
; Role is passed in EAX by user_enter():
;   1 ring3-a      tool broker + private data + sleep
;   2 ring3-b      private data + sleep (same VA as A)
;   3 rogue-mem    read kernel memory -> page fault kill
;   4 rogue-cap    SYS_HALT without CAP_ADMIN -> EPERM
;   5 allocator    allocate past a 2-page quota
;   6 rogue-ptr    pass a kernel pointer to SYS_WRITE -> kill
;   7 svc-ok       heartbeat + sleep loop (watchdog healthy)
;   8 svc-fault    fault immediately on every run (restart/quarantine)
;   9 svc-hang     long sleep with no heartbeat (watchdog kill)
;  10 window2     allocate 250 pages; overflow into the second window
;                 past USER_HEAP_LIMIT (role 10, cap 250)
;  11 filer       brokered file tools: read /notes/readme.txt, write
;                 /notes/from-agent.txt
;  12 filer-denied same call with an empty tool_mask (expect denial)
; ============================================================
BITS 32
ORG 0x40000000

%define SYS_WRITE      1
%define SYS_EXIT       3
%define SYS_SLEEP      8
%define SYS_HALT       11
%define SYS_TOOL_CALL  12
%define SYS_MEM_ALLOC  13
%define SYS_HEARTBEAT  14

%define USER_DATA      0x40001000

_start:
    cmp eax, 1
    je .role_a
    cmp eax, 2
    je .role_b
    cmp eax, 3
    je .role_mem
    cmp eax, 4
    je .role_cap
    cmp eax, 5
    je .role_alloc
    cmp eax, 6
    je .role_ptr
    cmp eax, 7
    je role_beat
    cmp eax, 8
    je role_fault
    cmp eax, 9
    je role_hang
    cmp eax, 10
    je role_window2
    cmp eax, 11
    je role_filer
    cmp eax, 12
    je role_filer_denied

    mov esi, msg_unknown
    call print
    jmp exit

; ---- A: tool broker, private data, sleep/wake ----
.role_a:
    mov esi, msg_a
    call print

    mov eax, SYS_TOOL_CALL
    mov ebx, 1
    mov ecx, 20
    int 0x80
    cmp eax, 41
    jne fail
    mov esi, msg_tool_ok
    call print

    mov dword [USER_DATA], 0xA1A1A1A1
    mov eax, SYS_SLEEP
    mov ebx, 300
    int 0x80

    cmp dword [USER_DATA], 0xA1A1A1A1
    jne fail
    mov esi, msg_a_ok
    call print
    jmp exit

; ---- B: same virtual data address as A ----
.role_b:
    mov esi, msg_b
    call print

    mov dword [USER_DATA], 0xB2B2B2B2
    mov eax, SYS_SLEEP
    mov ebx, 300
    int 0x80

    cmp dword [USER_DATA], 0xB2B2B2B2
    jne fail
    mov esi, msg_b_ok
    call print
    jmp exit

; ---- read kernel memory: must fault in ring3 ----
.role_mem:
    mov esi, msg_mem
    call print

    mov eax, [0x00100000]

    ; only reached if isolation failed
    mov esi, msg_fail
    call print
    jmp exit

; ---- privileged syscall without CAP_ADMIN ----
.role_cap:
    mov esi, msg_cap
    call print

    mov eax, SYS_HALT
    int 0x80
    cmp eax, -1
    jne fail

    mov esi, msg_cap_ok
    call print
    jmp exit

; ---- allocate until the per-agent quota says no ----
.role_alloc:
    mov esi, msg_alloc
    call print
    xor ecx, ecx

.alloc_loop:
    mov eax, SYS_MEM_ALLOC
    int 0x80
    cmp eax, -1
    je .alloc_denied

    test ecx, ecx
    jnz .alloc_next
    mov dword [eax], 0x5A5A5A5A
    cmp dword [eax], 0x5A5A5A5A
    jne fail

.alloc_next:
    inc ecx
    jmp .alloc_loop

.alloc_denied:
    cmp ecx, 2
    jne fail
    mov esi, msg_alloc_ok
    call print
    jmp exit

; ---- bad user pointer into SYS_WRITE ----
.role_ptr:
    mov esi, msg_ptr
    call print

    mov eax, SYS_WRITE
    mov ebx, 0x00100000
    int 0x80

    ; only reached if pointer validation failed
    mov esi, msg_fail
    call print
    jmp exit

; ---- helpers ----
fail:
    mov esi, msg_fail
    call print

exit:
    mov eax, SYS_EXIT
    int 0x80
.hang:
    jmp .hang

; ---- K5: allocate until quota, spilling into the second window ----
role_window2:
    mov esi, msg_window2
    call print

    xor ecx, ecx                  ; allocation counter

.win2_loop:
    mov eax, SYS_MEM_ALLOC
    int 0x80
    cmp eax, -1
    je .win2_done

    mov dword [eax], 0x5A5A5A5A
    cmp dword [eax], 0x5A5A5A5A
    jne fail

    inc ecx
    jmp .win2_loop

.win2_done:
    cmp ecx, 250
    jne fail
    mov esi, msg_window2_ok
    call print
    jmp exit

; ---- Y: brokered file tools — read /notes/readme.txt, write a file ----
role_filer:
    mov esi, msg_filer
    call print

    ; req at USER_DATA: path, buf, len
    mov dword [USER_DATA + 0], path_readme
    mov dword [USER_DATA + 4], USER_DATA + 0x40   ; read buffer (this data page)
    mov dword [USER_DATA + 8], 256
    mov eax, SYS_TOOL_CALL
    mov ebx, 10                                     ; file.read
    mov ecx, USER_DATA
    int 0x80
    cmp eax, 143                                    ; readme.txt is exactly 143 bytes
    jne fail
    cmp byte [USER_DATA + 0x40], 'A'                ; "AgentOS native storage..."
    jne fail
    mov esi, msg_filer_read
    call print

    mov dword [USER_DATA + 0], path_agent
    mov dword [USER_DATA + 4], msg_broker_write
    mov dword [USER_DATA + 8], 22
    mov eax, SYS_TOOL_CALL
    mov ebx, 11                                     ; file.write
    mov ecx, USER_DATA
    int 0x80
    cmp eax, 22
    jne fail
    mov esi, msg_filer_write
    call print
    jmp exit

; ---- Y: same call with an empty tool_mask — must be denied ----
role_filer_denied:
    mov esi, msg_filer2
    call print
    mov eax, SYS_TOOL_CALL
    mov ebx, 10                                     ; file.read
    mov ecx, USER_DATA
    int 0x80
    cmp eax, -1
    jne fail
    mov esi, msg_filer2_ok
    call print
    jmp exit

; ---- G: healthy heartbeat component ----
role_beat:
    mov esi, msg_beat
    call print

beat_loop:
    mov eax, SYS_HEARTBEAT
    int 0x80
    mov eax, SYS_SLEEP
    mov ebx, 120
    int 0x80
    jmp beat_loop

; ---- G: component that always faults ----
role_fault:
    mov esi, msg_fault
    call print

    mov eax, [0x00100000]

    mov esi, msg_fail
    call print
    jmp exit

; ---- G: component that hangs without heartbeating ----
role_hang:
    mov esi, msg_hang
    call print

    mov eax, SYS_SLEEP
    mov ebx, 100000
    int 0x80
    jmp role_hang

print:
    mov ebx, esi
    mov eax, SYS_WRITE
    int 0x80
    ret

; ---- Y: strings ----
msg_filer:       db '[filer] brokered file tool test', 10, 0
msg_filer_read:  db '[filer] file.read ok (143 bytes, starts with A)', 10, 0
msg_filer_write: db '[filer] file.write ok', 10, 0
msg_filer2:      db '[filer-denied] calling file.read with no mask', 10, 0
msg_filer2_ok:   db '[filer-denied] tool denied as expected', 10, 0
path_readme:     db '/notes/readme.txt', 0
path_agent:      db '/notes/from-agent.txt', 0
msg_broker_write: db 'hello from the broker', 10, 0

; ---- strings (inside the user code page) ----
msg_a:       db '[ring3-a] hello from ring3, testing tool broker', 10, 0
msg_tool_ok: db '[ring3-a] tool broker result OK', 10, 0
msg_a_ok:    db '[ring3-a] private data survived sleep: isolation OK', 10, 0
msg_b:       db '[ring3-b] hello from ring3, same virtual data address', 10, 0
msg_b_ok:    db '[ring3-b] private data survived sleep: isolation OK', 10, 0
msg_mem:     db '[rogue-mem] reading kernel memory at 0x00100000...', 10, 0
msg_cap:     db '[rogue-cap] calling SYS_HALT without CAP_ADMIN...', 10, 0
msg_cap_ok:  db '[rogue-cap] capability check denied the call', 10, 0
msg_alloc:   db '[allocator] allocating until the page quota is hit...', 10, 0
msg_alloc_ok:db '[allocator] memory quota enforced after 2 pages', 10, 0
msg_ptr:     db '[rogue-ptr] passing a kernel pointer to SYS_WRITE...', 10, 0
msg_beat:    db '[svc-ok] heartbeat component online', 10, 0
msg_fault:   db '[svc-fault] triggering a ring3 page fault...', 10, 0
msg_hang:    db '[svc-hang] going to sleep without heartbeating...', 10, 0
msg_window2: db '[window2] allocating 250 pages (heap spill into second window)...', 10, 0
msg_window2_ok: db '[window2] heap spill into second window: ok', 10, 0
msg_fail:    db '[ring3] FAIL: isolation check failed', 10, 0
msg_unknown: db '[ring3] unknown role', 10, 0
