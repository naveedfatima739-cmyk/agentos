# Milestone V — Signed Boot in the Release Gate (Plan)

> The signed-boot path is the strongest part of the security story and the
> one stage the gate never ran (documented as "deliberately excluded — not
> byte-flip deterministic"). It *is* deterministic once you flip a known
> byte: a known ASCII string in the signed region. This milestone makes the
> whole signed chain part of `make verify`.

## Design

Stages renumbered (9 stages): the restore step becomes stage 9/9, and the
new signed stage takes stage 8/8.

Stage 8/8 — **signed boot, end-to-end**:

1. `build_sign INTERACTIVE=1` — the `sign` target now forwards `INTERACTIVE`
   (Makefile fix), producing a signed *interactive* image.
2. **Boot #1 (permissive)** on a fresh disk: no `/boot.enforce` yet → gate
   prints permissive → demos complete → the operator types
   `echo 1 > /boot.enforce` and `halt`. The disk now carries the flag.
3. **Boot #2 (enforced)** on the same disk, same image:
   `[verify] /boot.enforce present; verifying image signature` →
   `[verify] enforced: signed image integrity OK` → demos complete.
4. **Tamper:** flip `0xFF` over the first occurrence of the string
   `GDT loaded` inside the image (its offset is deterministic via
   `grep -bo`) — that string lives in the signed `.text`/`.rodata` region.
   Boot #3 must refuse with `[verify] ENFORCED: signature mismatch; boot
   refused.` and never reach the demos.
5. The image under test is rebuilt three times by the flow itself, so the
   tamper can't leak into the tree state (stage 9 rebuilds normally).

## Phases — all ✅ COMPLETE

- [x] V.1 `Makefile` `sign` forwards `INTERACTIVE` (was signed only for non-interactive images)
- [x] V.2 Gate stage 8/9 — full signed chain, three boots on one image:
      permissive + `/boot.enforce` arming via the shell → enforced boot
      prints `integrity OK` and runs demos → one byte flipped in the signed
      region (`grep -abo -m1 "GDT loaded"` offset, `dd conv=notrunc`) → boot
      refused with `signature mismatch; boot refused` before demos
- [x] V.3 Tree restore renumbered to 9/9
- [x] V.4 v1.11 released

Two gate-assertion bugs caught in bring-up (wrong "demos complete" string
for the interactive signed image; `grep` needs `-a` on a binary). Both
fixed; full gate re-run green: **56/56** (2026-11-14).

**v1.11 released.**
