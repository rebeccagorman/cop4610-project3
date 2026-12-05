import struct, sys

BPS, SPC, RSVD, NFATS, FATSZ, TOTAL = 512, 1, 32, 2, 130, 16384
CL = BPS * SPC

def entry(name, attr, cluster, size=0):
    return (name.ljust(11).encode() + struct.pack("<BBBHHHHHHHI", attr, 0, 0, 0, 0, 0,
            cluster >> 16, 0, 0, cluster & 0xFFFF, size))

def main(path):
    img = bytearray(TOTAL * BPS)
    bs = bytearray(512)
    bs[0:3] = b"\xEB\x58\x90"; bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHBHHBHHHII", bs, 11, BPS, SPC, RSVD, NFATS, 0, 0, 0xF8, 0, 32, 64, 0, TOTAL)
    struct.pack_into("<IHHIHH", bs, 36, FATSZ, 0, 0, 2, 1, 6)
    bs[510:512] = b"\x55\xAA"
    img[0:512] = bs
    fat = [0] * (FATSZ * BPS // 4)
    fat[0], fat[1] = 0x0FFFFFF8, 0x0FFFFFFF
    for c in (2, 3, 4, 5):          
        fat[c] = 0x0FFFFFFF
    raw = struct.pack("<%dI" % len(fat), *fat)
    for i in range(NFATS):
        o = (RSVD + i * FATSZ) * BPS
        img[o:o + len(raw)] = raw
    data = (RSVD + NFATS * FATSZ) * BPS
    def put(c, ents):
        o = data + (c - 2) * CL
        img[o:o + 32 * len(ents)] = b"".join(ents)
    lfn = bytearray(32); lfn[0] = 0x41; lfn[11] = 0x0F
    deleted = bytearray(entry("GONE", 0x20, 0, 0)); deleted[0] = 0xE5
    put(2, [entry("MYVOL", 0x08, 0), bytes(lfn), entry("DIR1", 0x10, 3),
            bytes(deleted), entry("FILE1", 0x20, 5, 12)])
    put(3, [entry(".", 0x10, 3), entry("..", 0x10, 0), entry("SUB", 0x10, 4)])
    put(4, [entry(".", 0x10, 4), entry("..", 0x10, 3)])
    img[data + 3 * CL: data + 3 * CL + 12] = b"hello world\n"
    open(path, "wb").write(img)

main(sys.argv[1])
