#!/usr/bin/env python3
# AgentOS RSA-2048 key/signature tool.
#
# Usage:
#   python3 rsatool.py gen                       > keypair.txt
#   python3 rsatool.py sign keypair.txt file     > sig.bin
#   python3 rsatool.py cert keypair.txt msg      > rsa_test_vectors.h
#   python3 rsatool.py verify keypair.txt msg sig

import random
import sys
import hashlib

E = 65537
BITS = 2048
LIMBS = 64

def is_prime_mr(p, rounds=24):
    if p < 2: return False
    for s in [2,3,5,7,11,13,17,19,23,29,31,37]:
        if p == s: return True
        if p % s == 0: return False
    d = p - 1; r = 0
    while d % 2 == 0:
        d //= 2; r += 1
    for _ in range(rounds):
        a = random.randrange(2, p - 2)
        x = pow(a, d, p)
        if x == 1 or x == p - 1: continue
        for _ in range(r - 1):
            x = pow(x, 2, p)
            if x == p - 1: break
        else:
            return False
    return True

def gen_prime(bits):
    while True:
        p = random.getrandbits(bits) | (1 << (bits-1)) | 1
        if is_prime_mr(p): return p

def gen_key():
    while True:
        p = gen_prime(BITS // 2)
        q = gen_prime(BITS // 2)
        while q == p: q = gen_prime(BITS // 2)
        n = p * q
        phi = (p - 1) * (q - 1)
        if phi % E == 0: continue
        d = pow(E, -1, phi)
        return n, E, d

def load_key(path):
    n = e = d = None
    with open(path) as f:
        for line in f:
            if ':' in line:
                k, v = line.split(':', 1)
                k = k.strip(); v = v.strip()
                if k == 'n': n = int(v, 16)
                elif k == 'e': e = int(v, 16)
                elif k == 'd': d = int(v, 16)
    return n, e, d

def limbs_be(nbytes, bits):
    val = int.from_bytes(nbytes, 'big') if isinstance(nbytes, (bytes, bytearray)) else nbytes
    raw = val.to_bytes((bits + 7) // 8, 'big')
    words = []
    for i in range(0, len(raw), 4):
        words.append(int.from_bytes(raw[i:i+4], 'big'))
    return words

def main():
    if len(sys.argv) < 2:
        sys.stderr.write("usage: rsatool.py gen|sign keypair.txt file|cert keypair.txt msg > out\n")
        sys.exit(2)

    cmd = sys.argv[1]

    if cmd == 'gen':
        n, e, d = gen_key()
        print('n: %x' % n)
        print('e: %x' % e)
        print('d: %x' % d)
        return

    n, e, d = load_key(sys.argv[2])

    if cmd == 'sign':
        data = open(sys.argv[3], 'rb').read()
        h = hashlib.sha256(data).digest()
        m = int.from_bytes(h, 'big')
        s = pow(m, d, n)
        sys.stdout.buffer.write(s.to_bytes(BITS // 8, 'big'))
        return

    if cmd == 'verify':
        data = open(sys.argv[3], 'rb').read()
        s = int.from_bytes(open(sys.argv[4], 'rb').read(), 'big')
        h = hashlib.sha256(data).digest()
        m = int.from_bytes(h, 'big')
        ok = pow(s, e, n) == m
        print('verify:', 'OK' if ok else 'FAIL')
        sys.exit(0 if ok else 1)

    if cmd == 'cert':
        msg = open(sys.argv[3], 'rb').read()
        h = hashlib.sha256(msg).digest()
        m = int.from_bytes(h, 'big')
        s = pow(m, d, n)
        # emit little-endian 32-bit limbs (LSB first)
        raw = n.to_bytes(BITS // 8, 'big')
        nlimbs = [int.from_bytes(raw[i:i+4], 'big') for i in range(0, len(raw), 4)]
        nlimbs = nlimbs[::-1]
        slimbs = None
        sbytes = s.to_bytes(BITS // 8, 'big')
        slimbs = [int.from_bytes(sbytes[i:i+4], 'big') for i in range(0, len(sbytes), 4)]
        slimbs = slimbs[::-1]
        print('static const uint32_t RSA_N[64] = {')
        for i, w in enumerate(nlimbs):
            print('    0x%08xu,' % w)
        print('};')
        print('static const uint32_t RSA_SIG[64] = {')
        for i, w in enumerate(slimbs):
            print('    0x%08xu,' % w)
        print('};')
        print('static const uint32_t RSA_E = 0x%08xu;' % e)
        print('static const uint8_t  RSA_MSG_HASH[32] = {')
        for i, b in enumerate(h):
            sep = ',' if i < 31 else ' '
            print('    0x%02x%s' % (b, sep))
        print('};')

if __name__ == '__main__':
    main()
