"""Quarantine (1994) full-screen image / palette / KPG animation decoding.

IMG  = GIF87a/89a with the 6-byte signature replaced by "IMAGEX".
       Decoded here exactly as SKIPIT.EXE does it (sub_33c3c -> IJG rdgif.c
       derived reader at 0x3384c / 0x3356c / 0x33abc).
KPG  = delta animation for the bay screens, played by sub_24f3c (0x24f3c)
       with LZSS decompressor sub_44a90.

Only pure-python + numpy; no game code is executed.
"""
import struct
import numpy as np

SCREEN_W, SCREEN_H = 320, 200


class ImgError(Exception):
    pass


# --------------------------------------------------------------------------
# Palette helpers
# --------------------------------------------------------------------------
def vga6_to_rgb8(pal6):
    """6-bit VGA DAC values (0..63) -> 8-bit, the way a VGA DAC scales them."""
    p = np.asarray(pal6, dtype=np.uint16)
    return ((p << 2) | (p >> 4)).astype(np.uint8)


# --------------------------------------------------------------------------
# GIF LZW (mirrors sub_3340c get_code / sub_3356c LZWReadByte)
# --------------------------------------------------------------------------
def _lzw_decode(data, min_code_size, npixels):
    """Standard GIF variable-length LZW, max 12-bit codes, LSB-first bit packing.

    `data` is the concatenation of all data sub-blocks (length bytes removed).
    Returns up to npixels indices (bytes)."""
    clear = 1 << min_code_size
    eoi = clear + 1
    out = bytearray()
    # table: prefix/suffix as in IJG (0x93ab0 = prefix[4096] u16, 0x93ab6 = suffix[4096] u8)
    prefix = [0] * 4096
    suffix = [0] * 4096
    for i in range(clear):
        suffix[i] = i
    code_size = min_code_size + 1
    limit = clear * 2
    next_code = clear + 2
    old = None
    first = 0
    bitpos = 0
    nbits = len(data) * 8
    stack = bytearray()
    while len(out) < npixels:
        if bitpos + code_size > nbits:
            break  # "Ran out of GIF bits" (game returns EOI-ish garbage)
        # read code LSB-first
        byte = bitpos >> 3
        chunk = data[byte] | (data[byte + 1] << 8 if byte + 1 < len(data) else 0) | \
            (data[byte + 2] << 16 if byte + 2 < len(data) else 0)
        code = (chunk >> (bitpos & 7)) & ((1 << code_size) - 1)
        bitpos += code_size
        if code == clear:
            code_size = min_code_size + 1
            limit = clear * 2
            next_code = clear + 2
            old = None
            continue
        if code == eoi:
            break
        if old is None:
            out.append(code)
            old = first = code
            continue
        incode = code
        stack.clear()
        if code >= next_code:  # KwKwK case
            stack.append(first)
            code = old
        while code >= clear:
            stack.append(suffix[code])
            code = prefix[code]
        first = code
        stack.append(code)
        stack.reverse()
        out += stack
        if next_code < 4096:
            prefix[next_code] = old
            suffix[next_code] = first
            next_code += 1
            if next_code >= limit and code_size < 12:
                code_size += 1
                limit <<= 1
        old = incode
    return bytes(out[:npixels])


def parse_img(data, strict_game=True):
    """Decode an IMAGEX (.IMG) file.

    Returns dict(width, height, palette6 (256x3 uint8, 0..63), pixels (200x320 uint8
    as the game's 64000-byte buffer), raw (height x width uint8 image as stored),
    lsd_flags, interlaced).

    The game ignores the 6-byte signature; we only warn-check it.
    """
    if len(data) < 13:
        raise ImgError('too short')
    if data[:6] != b'IMAGEX':
        raise ImgError('bad signature %r' % data[:6])
    pos = 6
    scr_w, scr_h, flags, bg, aspect = struct.unpack_from('<HHBBB', data, pos)
    pos += 7
    palette6 = np.zeros((256, 3), np.uint8)
    if flags & 0x80:
        n = 2 << (flags & 7)
        tab = np.frombuffer(data, np.uint8, n * 3, pos).reshape(n, 3)
        palette6[:n] = tab >> 2  # sub_33794: each component >> 2
        pos += n * 3
    # block loop (0x338f7): 0x3b -> error, 0x21 -> skip extension, 0x2c -> image
    while True:
        if pos >= len(data):
            raise ImgError('no image descriptor')
        b = data[pos]
        pos += 1
        if b == 0x3B:
            raise ImgError('terminator before image')
        if b == 0x21:
            pos += 1  # label
            while data[pos]:
                pos += data[pos] + 1
            pos += 1
            continue
        if b == 0x2C:
            break
        # anything else is silently ignored by the game
    left, top, w, h, iflags = struct.unpack_from('<HHHHB', data, pos)
    pos += 9
    interlaced = bool(iflags & 0x40)
    if iflags & 0x80:
        n = 2 << (iflags & 7)
        tab = np.frombuffer(data, np.uint8, n * 3, pos).reshape(n, 3)
        palette6[:n] = tab >> 2
        pos += n * 3
    min_code = data[pos]
    pos += 1
    if not (2 <= min_code < 12):
        raise ImgError('bad LZW min code size %d' % min_code)
    blocks = bytearray()
    while pos < len(data) and data[pos]:
        ln = data[pos]
        blocks += data[pos + 1:pos + 1 + ln]
        pos += ln + 1
    idx = _lzw_decode(bytes(blocks), min_code, w * h)
    idx = idx + bytes(w * h - len(idx))
    raw = np.frombuffer(idx, np.uint8).reshape(h, w)
    if interlaced:  # GIF interlace pass order (0x33b48)
        order = list(range(0, h, 8)) + list(range(4, h, 8)) + list(range(2, h, 4)) + list(range(1, h, 2))
        deint = np.zeros_like(raw)
        for src_row, dst_row in enumerate(order):
            deint[dst_row] = raw[src_row]
        raw = deint
    # sub_33abc: row y (<200), pixel i of width w goes to x = 320 - (w - i)
    # (i.e. image is RIGHT-aligned in the 320-wide buffer; left/top are ignored)
    screen = np.zeros((SCREEN_H, SCREEN_W), np.uint8)
    hh = min(h, SCREEN_H)
    if w <= SCREEN_W:
        screen[:hh, SCREEN_W - w:] = raw[:hh]
    else:
        screen[:hh, :] = raw[:hh, w - SCREEN_W:]
    return dict(width=w, height=h, screen_w=scr_w, screen_h=scr_h, left=left, top=top,
                palette6=palette6, pixels=screen, raw=raw, lsd_flags=flags,
                image_flags=iflags, interlaced=interlaced, min_code=min_code)


# --------------------------------------------------------------------------
# KPG delta animation (sub_24f3c + sub_44a90)
# --------------------------------------------------------------------------
def lzss_decompress(src):
    """sub_44a90: LZSS with 8-bit flag bytes (MSB first, 1 = match).

    match = 2 bytes b0,b1: dist = ((b0 | (b1&7)<<8) - 1 & 0x7ff) + 1   (1..2048)
                           len  = (b1 >> 3) + 3                          (3..34)
    literal = 1 byte.  Stops when the source is exhausted (checked after each token).
    """
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        flags = src[i]
        i += 1
        for bit in range(8):
            if flags & (0x80 >> bit):
                b0, b1 = src[i], src[i + 1]
                i += 2
                dist = (((b0 | ((b1 & 7) << 8)) - 1) & 0x7FF) + 1
                ln = (b1 >> 3) + 3
                s = len(out) - dist
                for k in range(ln):
                    out.append(out[s + k] if s + k >= 0 else 0)
            else:
                out.append(src[i])
                i += 1
            if i >= n:
                break
    return bytes(out)


PLANE_BYTES = SCREEN_W * SCREEN_H // 4  # 16000


def apply_kpg_delta(screen, stream):
    """Apply one decompressed KPG frame stream to a 200x320 indexed screen (in place).

    stream = sequence of s16 words over Mode-X plane addresses a = 0..15999
    (pixel (x,y) with a = y*80 + x//4, plane = x%4):
        w >= 0 : skip w addresses
        w <  0 : n = -w; followed by n bytes for plane 0, n for plane 1,
                 n for plane 2, n for plane 3 (addresses a..a+n-1)
    until 16000 addresses are covered."""
    flat = screen.reshape(-1)
    a = 0
    p = 0
    while a < PLANE_BYTES:
        (w,) = struct.unpack_from('<h', stream, p)
        p += 2
        if w < 0:
            n = -w
            for plane in range(4):
                chunk = np.frombuffer(stream, np.uint8, n, p)
                p += n
                addrs = np.arange(a, a + n)
                flat[addrs * 4 + plane] = chunk  # y*320 + (a%80)*4 + plane == 4*a + plane
            a += n
        else:
            a += w
    return p


def parse_kpg(data):
    """Return (hdr_word0, nframes, [decompressed frame streams])."""
    w0, nframes = struct.unpack_from('<HH', data, 0)
    pos = 4
    frames = []
    # the player decodes nframes-1 records (loop `while f < nframes-1`)
    while pos + 2 <= len(data) and len(frames) < nframes - 1:
        (ln,) = struct.unpack_from('<H', data, pos)
        pos += 2
        frames.append(lzss_decompress(data[pos:pos + ln]))
        pos += ln
    return w0, nframes, frames, pos


def kpg_frames(base_pixels, kpg_data, pages=3):
    """Simulate the game: base image copied to all `pages` VGA pages (triple
    buffering, sub_8a222 rotates 3 page pointers), each delta applied to the
    current back page, then pages rotate.  Yields the displayed frames."""
    _, _, streams, _ = parse_kpg(kpg_data)
    bufs = [base_pixels.copy() for _ in range(pages)]
    cur = 0
    out = []
    for s in streams:
        apply_kpg_delta(bufs[cur], s)
        out.append(bufs[cur].copy())
        cur = (cur + 1) % pages
    return out
