#!/usr/bin/env python3
"""Convert an NDIF (Disk Copy 6.x) disk image into a raw sector image.

    python3 -m amigaxdev.mac.ndif2raw IMAGE OUT [--rsrc FORK]

Why this exists: hdiutil on current macOS does not recognise NDIF ("image not recognised"),
and unar does not parse it, so nothing off the shelf turns one into the raw image that
`amigaxdev.mac.hfs_extract`, hfsutils and the emulators read.

The block map lives in the image's RESOURCE FORK, as `bcem` 128; the data fork holds the
chunk payloads back to back. Read the fork from IMAGE's named fork on macOS
(IMAGE/..namedfork/rsrc), or give it with --rsrc when it was extracted separately (a raw
`.rsrc` file, or entry 2 of an AppleDouble file). A copy that lost the fork cannot be
converted. Chunk types:

  0x02  stored raw
  0x83  ADC (Apple Data Compression), byte-oriented LZSS

Any other chunk type stops the conversion. Sectors past the last mapped chunk are free
space and are zero-filled.

The uint32 at bcem+80 is labelled a checksum, but its algorithm is unidentified: Disk
Copy's add-then-rotate-right, its byte, long and little-endian variants and CRC-32 all
disagree with recorded values. A mismatch is therefore NOT evidence of a bad conversion,
and nothing may be gated on it. Validate the output structurally instead: when the MDB,
both B-trees, the catalog, every file's extents and the applications' resource maps
parse with hfs_extract, the chunks decoded correctly.
"""
import os
import struct
import sys

from amigaxdev.mac.resource_fork import find_resource, parse_resource_fork

SECTOR = 512


def adc_decompress(src, want):
    """Apple Data Compression: three opcodes, told apart by the top bits."""
    out = bytearray()
    i = 0
    while i < len(src) and len(out) < want:
        b = src[i]
        i += 1
        if b & 0x80:                      # literal run of 1..128 bytes
            n = (b & 0x7f) + 1
            out += src[i:i + n]
            i += n
            continue
        if b & 0x40:                      # long match: 3-byte opcode
            n = (b & 0x3f) + 4
            off = struct.unpack('>H', src[i:i + 2])[0] + 1
            i += 2
        else:                             # short match: 2-byte opcode
            n = ((b >> 2) & 0x0f) + 3
            off = ((b & 3) << 8 | src[i]) + 1
            i += 1
        if off > len(out):
            raise ValueError('ADC match reaches %d bytes back from %d' % (off, len(out)))
        for _ in range(n):
            out.append(out[-off])
    return bytes(out)


def dc_checksum(data):
    """Disk Copy's add-then-rotate-right over big-endian words. Reported for information
    only: it does not reproduce the value NDIF records (see the module docstring)."""
    s = 0
    for (w,) in struct.iter_unpack('>H', data):
        s = (s + w) & 0xffffffff
        s = ((s >> 1) | ((s & 1) << 31)) & 0xffffffff
    return s


def decode_ndif(data, rsrc, verbose=False):
    """Return the raw image of an NDIF image's data fork and resource fork."""
    bcem = find_resource(parse_resource_fork(rsrc, 'NDIF resource fork'), b'bcem', 128).body
    nl = bcem[4]
    name = bcem[5:5 + nl].decode('mac-roman', 'replace')
    sectors, = struct.unpack('>I', bcem[68:72])
    crc, = struct.unpack('>I', bcem[80:84])
    nchunks, = struct.unpack('>I', bcem[124:128])
    if 128 + nchunks * 12 > len(bcem):
        raise ValueError('bcem 128 is %d bytes, too short for %d map entries'
                         % (len(bcem), nchunks))
    if verbose:
        print('volume %r  %d sectors (%d bytes)  checksum $%08X  %d map entries'
              % (name, sectors, sectors * SECTOR, crc, nchunks))

    out = bytearray(sectors * SECTOR)
    covered = 0
    for i in range(nchunks):
        w0, off, ln = struct.unpack('>III', bcem[128 + i * 12:140 + i * 12])
        start, typ = w0 >> 8, w0 & 0xff
        if ln == 0:
            continue                      # free-space or terminator entry
        if off + ln > len(data):
            raise ValueError('chunk %d: %d bytes at %d run past the %d-byte data fork'
                             % (i, ln, off, len(data)))
        if typ == 0x02:
            blk = data[off:off + ln]
        elif typ == 0x83:
            blk = adc_decompress(data[off:off + ln], SECTOR * SECTOR)
        else:
            raise ValueError('chunk %d: unhandled type 0x%02x at sector %d'
                             % (i, typ, start))
        if start * SECTOR + len(blk) > len(out):
            raise ValueError('chunk %d: %d bytes at sector %d run past the %d-sector image'
                             % (i, len(blk), start, sectors))
        out[start * SECTOR:start * SECTOR + len(blk)] = blk
        covered = max(covered, start + len(blk) // SECTOR)
        if verbose:
            print('  chunk %2d  type 0x%02x  sector %6d  %7d -> %7d'
                  % (i, typ, start, ln, len(blk)))
    if verbose:
        got = dc_checksum(out)
        print('covered %d of %d sectors; the rest is zero-filled' % (covered, sectors))
        print('recorded checksum $%08X, add-then-ROR over this image $%08X%s'
              % (crc, got, '' if got == crc else
                 '  (algorithm unidentified: NOT a corruption signal; validate with '
                 'amigaxdev.mac.hfs_extract)'))
    return bytes(out)


def main(argv):
    args = argv[1:]
    rsrc_path = None
    if '--rsrc' in args:
        k = args.index('--rsrc')
        if k + 1 >= len(args):
            raise SystemExit(__doc__)
        rsrc_path = args[k + 1]
        del args[k:k + 2]
    if len(args) != 2:
        raise SystemExit(__doc__)
    src, dst = args
    data = open(src, 'rb').read()
    try:
        rsrc = open(rsrc_path or os.path.join(src, '..namedfork', 'rsrc'), 'rb').read()
    except OSError as e:
        raise SystemExit('%s: no resource fork (%s). The bcem block map is in it, so a '
                         'copy that lost the fork cannot be converted; pass --rsrc FORK '
                         'if it was extracted separately.' % (src, e))
    if not rsrc:
        raise SystemExit('%s: the resource fork is empty, so the bcem block map is missing'
                         % src)
    try:
        out = decode_ndif(data, rsrc, verbose=True)
    except ValueError as e:
        raise SystemExit('ndif2raw: %s' % e)
    with open(dst, 'wb') as f:
        f.write(out)
    print('wrote %s (%d bytes)' % (dst, len(out)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
