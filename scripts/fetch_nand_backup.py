#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0
"""Receive read-only backup chunks. Never executes commands on the camera."""
import argparse
import hashlib
import json
import pathlib
import urllib.request
import time


def digest(data):
    return hashlib.sha256(data).hexdigest()


def main():
    p = argparse.ArgumentParser()
    p.add_argument('output', type=pathlib.Path)
    p.add_argument('--url', default='http://10.9.9.1:2324')
    p.add_argument('--metadata-only', action='store_true')
    args = p.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))

    def get(route):
        with opener.open(args.url + route, timeout=180) as r:
            data = r.read()
            if r.status != 200 or len(data) != int(r.headers['Content-Length']):
                raise RuntimeError('Incomplete response: ' + route)
            return data

    state = {'status': 'incomplete', 'url': args.url, 'chunks': [], 'started_at': time.time()}

    def checkpoint():
        (args.output / 'backup-manifest.json').write_text(json.dumps(state, indent=2) + '\n')

    checkpoint()
    try:
        # Save startup evidence even if the MTD guard subsequently refuses reads.
        for name in ['boot', 'cmdline', 'mtd', 'info', 'map']:
            data = get('/' + name)
            (args.output / (name + '.txt')).write_bytes(data)
        info = json.loads((args.output / 'info.txt').read_bytes())
        state['geometry'] = info
        if info['schema'] != 1 or not info['read_only'] or info['flags'] & 0x400:
            raise RuntimeError('NAND is not verified read-only')
        if 'nand_full' not in (args.output / 'mtd.txt').read_text():
            raise RuntimeError('Whole-chip partition not found')
        if 'autoreflash' in (args.output / 'cmdline.txt').read_text():
            raise RuntimeError('Unexpected recovery boot mode')
        size, chunk_size = info['size'], info['chunk_size']
        if not 0 < size <= 1024 ** 3 or chunk_size != 4 * 1024 ** 2:
            raise RuntimeError('Unexpected size or chunk geometry')
        map_rows = [tuple(map(int, line.split())) for line in
                    (args.output / 'map.txt').read_text().splitlines()]
        if [row[0] for row in map_rows] != list(range(0, size, info['erase_size'])):
            raise RuntimeError('Incomplete bad block map')
        if any(value not in (0, 1) for _, value in map_rows):
            raise RuntimeError('Invalid bad block map')
        state['bad_block_offsets'] = [off for off, bad in map_rows if bad]
        if args.metadata_only:
            state['status'] = 'metadata-only; NAND backup NOT complete'
            checkpoint()
            print(json.dumps(info, indent=2), flush=True)
            return
        count = (size + chunk_size - 1) // chunk_size
        for kind in ['data', 'raw']:
            for i in range(count):
                length = min(chunk_size, size - i * chunk_size)
                if kind == 'raw':
                    length += length // info['page_size'] * info['oob_size']
                first = get(f'/{kind}/{i}')
                if len(first) != length:
                    raise RuntimeError(f'{kind}/{i}: incorrect length')
                h = digest(first)
                if kind == 'data':
                    second = get(f'/{kind}/{i}')
                    if len(second) != length or digest(second) != h:
                        raise RuntimeError(f'{kind}/{i}: two independent reads differ')
                name = f'{kind}-{i:03d}.bin'
                with (args.output / name).open('xb') as f:
                    f.write(first)
                if digest((args.output / name).read_bytes()) != h:
                    raise RuntimeError('Host readback mismatch: ' + name)
                state['chunks'].append({'file': name, 'offset': i * chunk_size,
                                        'bytes': length, 'sha256': h,
                                        'independent_reads': 2 if kind == 'data' else 1})
                checkpoint()
                print(f'{kind} {i + 1}/{count} verified, SHA256 {h[:16]}', flush=True)
        final_info = get('/info')
        (args.output / 'info-after.txt').write_bytes(final_info)
        state['final_geometry'] = json.loads(final_info)
        if state['final_geometry']['failed'] != info['failed']:
            raise RuntimeError('Uncorrectable ECC count increased during backup')
        final_map = get('/map')
        (args.output / 'map-after.txt').write_bytes(final_map)
        if final_map != (args.output / 'map.txt').read_bytes():
            raise RuntimeError('Bad block map changed during backup')
        state['status'] = 'complete; data double-read verified; raw+OOB saved'
        state['finished_at'] = time.time()
        checkpoint()
    except Exception as e:
        state['error'] = str(e)
        checkpoint()
        raise


if __name__ == '__main__':
    main()
