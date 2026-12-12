#!/usr/bin/env python3
"""FM loop cache placement: the C loop_for against a model of its rule
(first free run on the pages grid; eviction from a hand over the slots, the least
recently used of the next EVICT_SAMPLE loops of earlier fields; first empty slot);
random synthetic traffic, no game data."""
import ctypes as C
from pathlib import Path
import random
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / 'share/dos-runtime/audio'
CONFIG = ROOT / 'share/dos-runtime/example-port'
CACHE, PAGE, EVICT_SAMPLE, KEEP = 256, 256, 16, 1  # the example port's FM_LOOP_INDEX 1; fm_keep's default
FREE = 0xffffffff                   # a free slot's use time: never evicted


class Model:
    """loop_for's placement rule (with FM_LOOP_INDEX the lookup differs, not the placement)."""

    def __init__(self, pool_bytes):
        self.pool_pages = min(pool_bytes // PAGE, 256)
        self.used_page = [False] * 256
        self.key = [0] * CACHE
        self.used = [FREE] * CACHE
        self.page = [0] * CACHE
        self.pages = [0] * CACHE
        self.stamp = 2
        self.hand = 0

    def fit(self, pages):
        p = 0
        while p + pages <= self.pool_pages:
            if not any(self.used_page[p:p + pages]):
                return p
            p += pages
        return None

    def loop_for(self, key, nbytes, ok):
        pages = (nbytes + PAGE - 1) // PAGE
        for i in range(CACHE):
            if self.key[i] == key:
                self.used[i] = self.stamp
                return i
        if not ok:
            return -1
        slot = next((i for i in range(CACHE) if not self.key[i]), -1)
        p = self.fit(pages)
        while p is None or slot < 0:
            k, oldest = None, self.stamp - KEEP
            limit, h, seen, n = oldest, self.hand, 0, 0
            while n < CACHE and seen < EVICT_SAMPLE:
                if self.used[h] < limit:
                    seen += 1
                    if self.used[h] < oldest:
                        oldest, k = self.used[h], h
                h = (h + 1) % CACHE
                n += 1
            self.hand = h
            if k is None:
                return -1
            for i in range(self.pages[k]):
                self.used_page[self.page[k] + i] = False
            self.key[k], self.used[k] = 0, FREE
            if slot < 0:
                slot = k
            p = self.fit(pages)
        for i in range(pages):
            self.used_page[p + i] = True
        self.key[slot], self.used[slot] = key, self.stamp
        self.page[slot], self.pages[slot] = p, pages
        return slot


def checks(source):
    with tempfile.TemporaryDirectory(prefix='fm-cache-', dir=ROOT/'tmp') as td:
        p = Path(td)
        (p/'fm.c').write_text(source + '''
static int8_t check_pool[70000];
void check_init(uint32_t bytes) { fm_init(check_pool, bytes); }
int check_loop(uint32_t key, uint16_t bytes, int ok) { return loop_for(key, bytes, ok); }
int check_page(int slot) { return cache[slot].page; }
void check_touch(int slot) { cache_used[slot] = stamp; }
void check_tick(void) { ++stamp; }
''')
        subprocess.run(['cc', '-shared', '-fPIC', '-O2', '-std=c99', '-Wall',
                        '-Wextra', '-Werror', '-I'+str(SRC), '-I'+str(CONFIG), str(p/'fm.c'),
                        '-o', str(p/'fm.so')], check=True)
        lib = C.CDLL(str(p/'fm.so'))
        lib.check_init.argtypes = [C.c_uint32]
        lib.check_loop.argtypes = [C.c_uint32, C.c_uint16, C.c_int]
        calls = 0
        for seed, pool_bytes in enumerate((65536, 70000, 40000, 16384, 9000)):
            rng = random.Random(seed)
            lib.check_init(pool_bytes)
            model = Model(pool_bytes)
            # Distinct keys; lg in the key fixes the loop length, as in voice_cmd.
            keys = list({rng.randrange(1 << 25) | rng.choice((3, 4, 7, 8, 9, 10, 11, 12)) << 25
                         for _ in range(rng.choice((80, 200, 400)))})
            for field in range(400):
                for _ in range(rng.randrange(9)):
                    key = rng.choice(keys)
                    nbytes, ok = 1 << (key >> 25), int(rng.random() < 0.9)
                    want, got = model.loop_for(key, nbytes, ok), lib.check_loop(key, nbytes, ok)
                    assert got == want, f'slot {got} != {want}, pool {pool_bytes}, field {field}'
                    if got >= 0:
                        assert lib.check_page(got) == model.page[got], \
                            f'page {lib.check_page(got)} != {model.page[got]}, pool {pool_bytes}, field {field}'
                    calls += 1
                # a continuing note refreshes its slot without a lookup
                live = [i for i in range(CACHE) if model.key[i]]
                if live and rng.random() < 0.5:
                    i = rng.choice(live)
                    model.used[i] = model.stamp
                    lib.check_touch(i)
                model.stamp += 1
                lib.check_tick()
        return calls


def main():
    source = (SRC/'fm_paula.c').read_text()
    if '--sabotage' not in sys.argv:
        print('FM loop cache:', checks(source), 'lookups match')
        return
    # (the earlier-fit bound only matters with every slot taken and pages free: never with a slot
    # per pool page, the example port's FM_LOOP_INDEX)
    for name, old, new in (
            ('freed hint', 'first_free = a;', '(void)a;'),
            ('grid', '(uint16_t)(a - a % pages)', 'a'),
            ('tie', 'if (cache_used[h] < oldest) {', 'if (cache_used[h] <= oldest) {'),
            ('hand', '            hand = h;', '            (void)h;'),
            ('sample', 'seen < EVICT_SAMPLE', 'seen < EVICT_SAMPLE * 2'),
            ('last field', 'oldest = stamp - fm_keep;', 'oldest = stamp;'),
            ('first empty', '            slot = (int16_t)i;\n            break;',
             '            slot = (int16_t)i;')):
        assert source.count(old) == 1, name
        try:
            checks(source.replace(old, new))
        except AssertionError as e:
            print(f'caught {name}: {e}')
        else:
            raise AssertionError(f'{name} escaped')


if __name__ == '__main__':
    main()
