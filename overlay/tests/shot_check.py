# Reads shot_test's PNGs with Python's own zlib and checks every pixel.
import struct, sys, zlib
def pixel(x, y):
    return ((x*7+y)&15) | (((x+y*3)&15)<<4) | (((x^y)&15)<<8) | (((x//3+y)&15)<<12)
for w, h in ((448, 720), (672, 1080)):
    d = open(f"{sys.argv[1]}/{w}x{h}.png", "rb").read()
    assert d[:8] == b"\x89PNG\r\n\x1a\n"
    i, idat, chunks = 8, b"", []
    while i < len(d):
        n, t = struct.unpack(">I4s", d[i:i+8]); body = d[i+8:i+8+n]
        assert struct.unpack(">I", d[i+8+n:i+12+n])[0] == zlib.crc32(t + body), t
        chunks.append(t); idat += body if t == b"IDAT" else b""; i += 12 + n
    assert chunks == [b"IHDR", b"IDAT", b"IEND"], chunks
    assert d[16:29] == struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    raw = zlib.decompress(idat); row = w*3+1
    assert len(raw) == h*row
    for y in range(h):
        assert raw[y*row] == 0
        for x in range(w):
            p = pixel(x, y); a = p >> 12
            want = bytes(((p >> (4*c)) & 15) * 17 * a // 15 for c in range(3))
            got = raw[y*row+1+x*3:y*row+4+x*3]
            assert got == want, (w, h, x, y, got, want)
print("passed")
