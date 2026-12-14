# Fabrique des PNG de tous les types (Python standard seulement : zlib, struct) et leur version RGBA attendue,
# ainsi qu'un fichier gzip. Les filtres de ligne sont choisis au hasard pour tous les tester.
import sys, os, random, zlib, struct, gzip
d = sys.argv[1]; os.makedirs(d, exist_ok=True)
random.seed(7)

def chunk(t, data): return struct.pack(">I", len(data)) + t + data + struct.pack(">I", zlib.crc32(t + data) & 0xffffffff)

def paeth(a, b, c):
    p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)

def filtre(rows, bpp):
    out = b""; prev = bytes(len(rows[0])) if rows else b""
    for r in rows:
        f = random.randrange(5); o = bytearray()
        for i in range(len(r)):
            a = r[i - bpp] if i >= bpp else 0; b = prev[i]; c = prev[i - bpp] if i >= bpp else 0
            o.append((r[i] - [0, a, b, (a + b) // 2, paeth(a, b, c)][f]) & 255)
        out += bytes([f]) + bytes(o); prev = r
    return out

def pack(samples, depth):           # liste d'échantillons -> octets (1/2/4/8/16 bits)
    if depth == 8: return bytes(samples)
    if depth == 16: return b"".join(struct.pack(">H", s) for s in samples)
    o = bytearray(); acc = 0; n = 0
    for s in samples:
        acc = (acc << depth) | s; n += depth
        if n == 8: o.append(acc); acc = 0; n = 0
    if n: o.append(acc << (8 - n))
    return bytes(o)

def png(nom, w, h, ctype, depth, pix, plte=None, trns=None, interlace=False, level=6):
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    bpp = max(1, chans * depth // 8)
    def lignes(xs, ys):
        return [pack([s for x in xs for s in pix[y][x]], depth) for y in ys]
    if not interlace: raw = filtre(lignes(range(w), range(h)), bpp)
    else:
        raw = b""
        for sx, sy, dx, dy in [(0,0,8,8),(4,0,8,8),(0,4,4,8),(2,0,4,4),(0,2,2,4),(1,0,2,2),(0,1,1,2)]:
            xs, ys = list(range(sx, w, dx)), list(range(sy, h, dy))
            if xs and ys: raw += filtre(lignes(xs, ys), bpp)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ctype, 0, 0, 1 if interlace else 0))
    if plte: data += chunk(b"PLTE", b"".join(bytes(c) for c in plte))
    if trns is not None: data += chunk(b"tRNS", trns)
    z = zlib.compress(raw, level)
    data += chunk(b"IDAT", z[:len(z) // 2]) + chunk(b"IDAT", z[len(z) // 2:]) + chunk(b"IEND", b"")
    open(os.path.join(d, nom + ".png"), "wb").write(data)
    return lambda rgba: open(os.path.join(d, nom + ".png.rgba"), "wb").write(bytes(v for p in rgba for v in p))

W, H = 37, 23
def to8(v, depth): return v >> 8 if depth == 16 else (v if depth == 8 else v * 255 // ((1 << depth) - 1))
for ctype, depths in [(0, [1, 2, 4, 8, 16]), (2, [8, 16]), (3, [1, 2, 4, 8]), (4, [8, 16]), (6, [8, 16])]:
    for depth in depths:
        for inter in (False, True):
            mx = (1 << depth) - 1
            chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
            pix = [[tuple(random.randint(0, mx) for _ in range(chans)) for x in range(W)] for y in range(H)]
            nom = "t%d-%dbits%s" % (ctype, depth, "-entrelace" if inter else "")
            plte = trns = None
            if ctype == 3:
                plte = [(random.randrange(256), random.randrange(256), random.randrange(256)) for _ in range(1 << depth)]
                alph = [random.randrange(256) for _ in range(len(plte) // 2)]
                trns = bytes(alph)
            if ctype == 0 and depth == 8: trns = struct.pack(">H", pix[0][0][0])
            if ctype == 2 and depth == 8: trns = struct.pack(">HHH", *pix[1][1])
            ecr = png(nom, W, H, ctype, depth, pix, plte, trns, inter)
            out = []
            for y in range(H):
                for x in range(W):
                    p = pix[y][x]
                    if ctype == 0:
                        g = to8(p[0], depth); a = 0 if (trns and p[0] == pix[0][0][0]) else 255; out.append((g, g, g, a))
                    elif ctype == 2:
                        a = 0 if (trns and p == pix[1][1]) else 255; out.append((to8(p[0], depth), to8(p[1], depth), to8(p[2], depth), a))
                    elif ctype == 3:
                        c = plte[p[0]]; a = trns[p[0]] if p[0] < len(trns) else 255; out.append((c[0], c[1], c[2], a))
                    elif ctype == 4:
                        g = to8(p[0], depth); out.append((g, g, g, to8(p[1], depth)))
                    else:
                        out.append(tuple(to8(v, depth) for v in p))
            ecr(out)
# grande image peu compressible + compression nulle (blocs « stockés »)
pix = [[(x % 256, y % 256, (x * y) % 256) for x in range(700)] for y in range(300)]
ecr = png("grand-stocke", 700, 300, 2, 8, pix, level=0); ecr([p + (255,) for r in pix for p in r])
txt = bytes(random.choice(b"abcdefgh ") for _ in range(200000)) + os.urandom(5000)
open(os.path.join(d, "texte.gz"), "wb").write(gzip.compress(txt)); open(os.path.join(d, "texte.gz.rgba"), "wb").write(txt)
