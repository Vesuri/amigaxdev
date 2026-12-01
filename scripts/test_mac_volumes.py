#!/usr/bin/env python3
"""The shared Macintosh volume readers take a volume apart exactly, from each container form.

    test_mac_volumes.py

Builds a small HFS volume with hfsutils (`hformat`, then `hcopy -m` of a MacBinary file made by
amigaxdev.mac.macbin from a host file with a resource fork and Finder info), and checks:

- hfs_extract reads the file's type, creator and both forks back unchanged from the bare
  volume, and its resources parse;
- the same volume inside an Apple partition map (with a zero driver descriptor map, as Toast
  leaves it, and with an 'ER' one) reads the same; a map with two HFS partitions needs
  --partition, and a partition past the image's end is refused;
- ndif2raw turns an NDIF image of the volume (stored and ADC chunks, all three ADC opcodes)
  back into the identical raw image, and refuses an unknown chunk type and an ADC match that
  reaches before the chunk's start;
- an NDIF data fork given to hfs_extract is refused with a pointer to ndif2raw.

macOS only (named forks, the xattr tool); needs hfsutils. Writes nothing outside a temporary
directory.
"""
import io
import contextlib
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / 'share' / 'pylib'))
from amigaxdev.mac import hfs_extract, macbin, ndif2raw  # noqa: E402
from amigaxdev.mac.resource_fork import find_resource, parse_resource_fork  # noqa: E402

SECTORS = 1600                       # an 800 KB volume
DATA = bytes(range(256)) * 9 + b'tail'
BODY = b'resource body \x00\x01\x02'


def fail(msg):
    sys.exit('FAIL: ' + msg)


def resource_fork(kind, rid, body):
    """A minimal resource fork holding one resource (no names)."""
    data = struct.pack('>I', len(body)) + body
    type_list = struct.pack('>H4sHH', 0, kind, 0, 10) + struct.pack('>hHB3sI', rid, 0xFFFF, 0,
                                                                     b'\0\0\0', 0)
    data_off, map_off = 256, 256 + len(data)
    rmap = bytearray(28) + type_list
    struct.pack_into('>HH', rmap, 24, 28, len(rmap))
    header = struct.pack('>IIII', data_off, map_off, len(data), len(rmap))
    rmap[:16] = header
    return header + bytes(240) + data + bytes(rmap)


def run(args, home):
    r = subprocess.run(args, capture_output=True, text=True, env=dict(os.environ, HOME=str(home)))
    if r.returncode:
        fail('%s exited %d: %s%s' % (' '.join(args), r.returncode, r.stdout, r.stderr))


def build_volume(tmp):
    """-> the bytes of a bare HFS volume holding one file with both forks."""
    host = tmp / 'Sample'
    host.write_bytes(DATA)
    (host / '..namedfork' / 'rsrc').write_bytes(resource_fork(b'TEST', 128, BODY))
    finfo = b'TYPECRTR' + bytes(24)
    run(['xattr', '-wx', 'com.apple.FinderInfo', finfo.hex(), str(host)], tmp)
    (tmp / 'Sample.bin').write_bytes(macbin.encode(str(host)))
    image = tmp / 'vol.hfs'
    image.write_bytes(bytes(SECTORS * 512))
    run(['hformat', '-l', 'TestVol', str(image)], tmp)
    run(['hmount', str(image)], tmp)
    try:
        run(['hmkdir', ':Folder'], tmp)
        run(['hcopy', '-m', str(tmp / 'Sample.bin'), ':Folder:'], tmp)
    finally:
        run(['humount', str(image)], tmp)
    return image.read_bytes()


def check_volume(raw, label, entry=None):
    v = hfs_extract.HFS(hfs_extract.volume(raw, entry))
    if v.name != 'TestVol':
        fail('%s: volume name %r' % (label, v.name))
    f = v.find('TestVol/Folder/Sample')
    if (f['type'], f['creator']) != ('TYPE', 'CRTR'):
        fail('%s: type/creator %s/%s' % (label, f['type'], f['creator']))
    if v.data_fork(f) != DATA:
        fail('%s: the data fork differs' % label)
    if find_resource(parse_resource_fork(v.rsrc_fork(f)), b'TEST', 128).body != BODY:
        fail('%s: the resource fork differs' % label)
    if hfs_extract.resources(v.rsrc_fork(f))['TEST'][0][2] != BODY:
        fail('%s: hfs_extract.resources differs' % label)


def map_entry(count, start, blocks, typ, name):
    e = bytearray(512)
    e[:2] = b'PM'
    struct.pack_into('>III', e, 4, count, start, blocks)
    e[16:16 + len(name)] = name
    e[48:48 + len(typ)] = typ
    return bytes(e)


def partitioned(vol, ddm, extra_hfs=False):
    blocks = len(vol) // 512
    entries = [(1, 3, b'Apple_partition_map', b'Apple'), (4, blocks, b'Apple_HFS', b'MacOS')]
    if extra_hfs:
        entries.append((4 + blocks, blocks, b'Apple_HFS', b'Second'))
    image = ddm.ljust(512, b'\0')
    for start, n, typ, name in entries:
        image += map_entry(len(entries), start, n, typ, name)
    image = image.ljust(4 * 512, b'\0') + vol
    if extra_hfs:
        image += vol
    return image + bytes(64 * 512)


def adc(chunk):
    """ADC-compress CHUNK: offset-1 repeats as long (4..67) and short (3..18) matches, the rest
    as literal runs. -> (bytes, set of opcode kinds used)."""
    out, kinds, lit, i = bytearray(), set(), bytearray(), 0

    def flush():
        while lit:
            n = min(128, len(lit))
            out.append(0x80 | (n - 1))
            out.extend(lit[:n])
            del lit[:n]
            kinds.add('literal')
    while i < len(chunk):
        run_len = 0
        while i > 0 and i + run_len < len(chunk) and chunk[i + run_len] == chunk[i - 1] \
                and run_len < 67:
            run_len += 1
        if run_len >= 19:
            flush()
            out += bytes([0x40 | (run_len - 4), 0, 0])
            kinds.add('long')
        elif run_len >= 3:
            flush()
            out += bytes([(run_len - 3) << 2, 0])
            kinds.add('short')
        else:
            lit.append(chunk[i])
            i += 1
            continue
        i += run_len
    flush()
    return bytes(out), kinds


def ndif(raw, name=b'TestVol'):
    """-> (data fork, resource fork, ADC opcodes used) of an NDIF image of RAW, in 64-sector
    chunks: all-zero chunks left unmapped (free space), the rest alternately stored and ADC.
    The alternate MDB in the second-to-last sector keeps the last chunk mapped."""
    data, entries, kinds, skipped = bytearray(), [], set(), 0
    sectors = len(raw) // 512
    for start in range(0, sectors, 64):
        chunk = raw[start * 512:min(start + 64, sectors) * 512]
        if not any(chunk):
            skipped += 1
            continue
        if len(entries) % 2:
            typ, payload = 0x02, chunk
        else:
            payload, used = adc(chunk)
            typ, kinds = 0x83, kinds | used
        entries.append(((start << 8) | typ, len(data), len(payload)))
        data += payload
    if not skipped or len(entries) < 2:
        fail('the NDIF fixture needs unmapped free space and both chunk types')
    entries.append(((sectors << 8) | 0xFF, len(data), 0))
    bcem = bytearray(128)
    bcem[4] = len(name)
    bcem[5:5 + len(name)] = name
    struct.pack_into('>I', bcem, 68, len(raw) // 512)
    struct.pack_into('>I', bcem, 124, len(entries))
    for e in entries:
        bcem += struct.pack('>III', *e)
    return bytes(data), resource_fork(b'bcem', 128, bytes(bcem)), kinds


def refused(call, want):
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            call()
    except (SystemExit, ValueError) as e:
        if want in str(e):
            return True
        fail('refused with %r, want %r' % (str(e), want))
    return False


def main():
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        vol = build_volume(tmp)
        check_volume(vol, 'bare volume')
        check_volume(partitioned(vol, b''), 'partition map, zero DDM')
        check_volume(partitioned(vol, b'ER\x02\x00'), 'partition map, ER DDM')
        two = partitioned(vol, b'', extra_hfs=True)
        if not refused(lambda: hfs_extract.volume(two), '--partition'):
            fail('two HFS partitions were read without --partition')
        check_volume(two, 'second of two partitions', entry=3)
        short = partitioned(vol, b'')[:len(vol)]
        if not refused(lambda: hfs_extract.volume(short), 'runs past'):
            fail('a partition past the image end was read')
        lost = bytearray(partitioned(vol, b''))
        struct.pack_into('>I', lost, 512 + 4, 3)              # the map claims a third entry
        if not refused(lambda: hfs_extract.volume(bytes(lost)), 'partition map is short'):
            fail('a partition map missing an entry was read')
        print('HFS PASS: bare, two partition-map forms and --partition read the same forks')

        data, rsrc, kinds = ndif(vol)
        if kinds != {'literal', 'short', 'long'}:
            fail('the NDIF fixture used ADC opcodes %s, want all three' % sorted(kinds))
        if ndif2raw.decode_ndif(data, rsrc) != vol:
            fail('ndif2raw output differs from the volume')
        check_volume(ndif2raw.decode_ndif(data, rsrc), 'NDIF round trip')
        image = tmp / 'vol.img'
        image.write_bytes(data)
        (image / '..namedfork' / 'rsrc').write_bytes(rsrc)
        with contextlib.redirect_stdout(io.StringIO()):
            ndif2raw.main(['ndif2raw', str(image), str(tmp / 'out.raw')])
        if (tmp / 'out.raw').read_bytes() != vol:
            fail('ndif2raw on the named fork differs from the volume')
        bcem = bytearray(find_resource(parse_resource_fork(rsrc), b'bcem', 128).body)
        stored = next(128 + 12 * i for i in range(struct.unpack_from('>I', bcem, 124)[0])
                      if bcem[128 + 12 * i + 3] == 0x02)
        bcem[stored + 3] = 0x80                                   # the first stored chunk
        bad = resource_fork(b'bcem', 128, bytes(bcem))
        if not refused(lambda: ndif2raw.decode_ndif(data, bad), 'unhandled type 0x80'):
            fail('an unknown chunk type was decoded')
        if not refused(lambda: ndif2raw.adc_decompress(bytes([0x00, 0x00]), 64), 'reaches'):
            fail('an ADC match before the chunk start was decoded')
        if not refused(lambda: hfs_extract.HFS(data), 'amigaxdev.mac.ndif2raw'):
            fail('hfs_extract read an NDIF data fork')
        print('NDIF PASS: stored and ADC chunks round-trip; bad chunks and NDIF input are refused')


if __name__ == '__main__':
    main()
