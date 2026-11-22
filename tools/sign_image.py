#!/usr/bin/env python3
# sign_image.py FILE BUILD_DIR/VERIFY.BIN
#
# Signs a kernel.elf such that everything before the .verify_blob section
# (i.e. [_start, __verify_blob_start)) is covered by the signature in the
# blob. Reads (or creates) a development keypair at tools/devkey.txt.
#
# Blob layout (little-endian 32-bit words throughout):
#   magic   8 bytes  "AGTSIG2\0"  (must match verify_signed.c)
#   n       256 bytes  (64 little-endian u32 words)
#   e       4 bytes   (uint32 LE, 65537)
#   sig     256 bytes  (64 little-endian u32 words)
#   pad     zeros to 4096 bytes

import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rsatool

def program_header_offset(path):
    """File offset where the first LOAD segment's memory image starts."""
    data = open(path, 'rb').read()
    e_phoff = struct.unpack_from('<I', data, 0x1c)[0]
    e_phentsize = struct.unpack_from('<H', data, 0x2a)[0]
    e_phnum = struct.unpack_from('<H', data, 0x2c)[0]
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type = struct.unpack_from('<I', data, off)[0]
        if p_type == 1:  # PT_LOAD
            return struct.unpack_from('<I', data, off + 0x04)[0]  # p_offset
    raise RuntimeError('no PT_LOAD')

def section_file_offset(path, name):
    data = open(path, 'rb').read()
    if data[:4] != b'\x7fELF':
        raise RuntimeError('not an ELF')
    e_shoff = struct.unpack_from('<I', data, 0x20)[0]
    e_shentsize = struct.unpack_from('<H', data, 0x2e)[0]
    e_shnum = struct.unpack_from('<H', data, 0x30)[0]
    e_shstrndx = struct.unpack_from('<H', data, 0x32)[0]
    shstr_off = struct.unpack_from('<I', data, e_shoff + e_shstrndx * e_shentsize + 0x10)[0]
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        name_off = struct.unpack_from('<I', data, off)[0]
        end = data.index(b'\0', shstr_off + name_off)
        sname = data[shstr_off + name_off:end].decode()
        if sname == name:
            return struct.unpack_from('<I', data, off + 0x10)[0]   # sh_offset
    raise RuntimeError('section %s not found' % name)

def word_bytes(words):
    out = b''
    for w in words:
        out += struct.pack('<I', w & 0xFFFFFFFF)
    return out

def main():
    target, outpath = sys.argv[1], sys.argv[2]

    keyfile = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'devkey.txt')
    if not os.path.exists(keyfile):
        n, e, d = rsatool.gen_key()
        with open(keyfile, 'w') as f:
            f.write('n: %x\ne: %x\nd: %x\n' % (n, e, d))

    n, e, d = rsatool.load_key(keyfile)

    sh_off = section_file_offset(target, '.verify_blob')
    start_off = program_header_offset(target)

    data = open(target, 'rb').read()

    # hash the memory image [_start, .verify_blob) — same range the kernel
    # hashes at boot. In this linear layout that is one contiguous file range.
    h = hashlib.sha256(data[start_off:sh_off]).digest()
    m = int.from_bytes(h, 'big')
    sig_int = pow(m, d, n)

    n_words = [int.from_bytes(n.to_bytes(256, 'big')[i:i+4], 'big') for i in range(0, 256, 4)][::-1]
    s_words = [int.from_bytes(sig_int.to_bytes(256, 'big')[i:i+4], 'big') for i in range(0, 256, 4)][::-1]

    blob = b'AGTSIG2\0' + word_bytes(n_words) + struct.pack('<I', e) + word_bytes(s_words)
    blob += b'\0' * (4096 - len(blob))

    with open(outpath, 'wb') as f:
        f.write(blob)

if __name__ == '__main__':
    main()
