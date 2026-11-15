# Milestone L — Signed Boot (Plan)

> Goal: cryptographically sign the kernel image at build time and refuse to
> boot images whose signature does not verify. This is the feature that turns
> "we noticed the image changed" into "only the signer's images can boot".

## Phases — all ✅ COMPLETE

- **L1 — SHA-256 (freestanding)**: full FIPS-180-4 implementation with
  known-answer tests (empty string, "abc", "The quick brown fox…").
  Build flag `CRYPTOTEST=1` runs the KATs before the scheduler starts.
- **L2 — RSA-2048 verify (freestanding)**: 64-limb little-endian schoolbook
  arithmetic, compare-and-subtract reduction; no windowing, audit-friendly.
  `powl(sig, 65537, n)` compared against the SHA-256 hash — KAT passes at boot.
- **L3 — Build-time signer**: `tools/rsatool.py` (keygen/sign/cert) and
  `tools/sign_image.py`. Two-pass build: pass 1 links a zeroed `.verify_blob`
  section; signer hashes `[__image_start, __verify_blob_start)` (PROGBITS-only,
  byte-identical in file and memory) with SHA-256, signs with RSA-2048,
  writes `build/verify.bin`; pass 2 relinks so the blob carries the signature.
  Dev keypair lives at `tools/devkey.txt` (generated, NOT committed to the repo
  by default — see note below).
- **L4 — Boot gate**: when `/boot.enforce` exists, the kernel reads the blob,
  checks the `AGENTOSIG2\0` magic, recomputes the hash over the signed region and
  RSA-verifies it. Mismatch (any 1 bit flipped in `.text`) → boot refused, halt.
  No `/boot.enforce` → permissive boot (development workflow preserved).

## Build & verify

```bash
make sign        # two-pass build producing a signed image
timeout 20 qemu-system-x86_64 -kernel build/kernel.elf \
  -drive file=build/disk.img,format=raw,if=ide -display none -serial stdio -no-reboot -m 128M
```

To enroll an image for enforced signed boot, create `/boot.enforce` on the disk
(e.g. via the TAMPER=1 demo's `tamper_armed=1` run, since normal dev boot is
deliberately permissive).

## Evidence

- `[cryptotest] rsa-2048: PASS` — RSA-2048 verifies the embedded signature.
- `[verify] /boot.enforce present; verifying image signature`
- `[verify] enforced: signed image integrity OK`
- Corrupt one byte in `.text` → `[verify] ENFORCED: signature mismatch; boot refused.`
- Re-sign → boot passes again.

## Status

- [x] L1 SHA-256
- [x] L2 RSA-2048 verify
- [x] L3 build-time signing
- [x] L4 boot gate (refuses unsigned/mismatched images at boot)

**v1.2 released.**
