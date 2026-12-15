#!/usr/bin/env python3
"""Exercise the merge engine independently of format parsing and downloads."""
from pathlib import Path
import ipaddress as ip
import os
import random
import subprocess as sp
from tempfile import TemporaryDirectory

base = Path(__file__).resolve().parents[1]
rng = random.Random(72)


def run(rows, compact=1, quota=100_000_000, reserve=0, error=None):
    raw = ('\n'.join(rows) + '\n') if rows else ''
    with TemporaryDirectory() as work:
        result = sp.run([binary, work, str(quota), str(reserve), str(compact)],
                        input=raw, text=True, capture_output=True, timeout=30)
        if error:
            assert result.returncode == 1 and error in result.stderr, result.stderr
            return
        assert result.returncode == 0, result.stderr
        assert not list(Path(work).iterdir())
        return result.stdout.splitlines()


with TemporaryDirectory() as build:
    binary = Path(build) / 'merge'
    sp.run(['gcc', '-O2', '-std=c11', '-Wall', '-Wextra', '-Werror',
            *os.getenv('MERGE_CFLAGS', '').split(),
            base / 'src/merge.c', base / 'tests/merge_cli.c', '-o', binary], check=True)

    longest = '.'.join(['a' * 63] * 3 + ['b' * 61])
    assert len(longest) == 253
    assert run([]) == []
    assert run(['d:' + longest], quota=0) == ['d:' + longest]
    assert run(['d:' + longest, '-e:' + longest]) == []
    for compact in [0, 1]:
        assert run(['d:x.net', 'd:y.x.net', 'd:a.net', '-e:x.net', '-e:a.net'], compact) == ['d:y.x.net']
        assert not run(['d:x.net', 'd:y.x.net', '-d:x.net', '-e:x.net'], compact)
        assert not run(['d:y.x.net', '-e:x.net', '-e:y.x.net'], compact)
    many = [f'{t}:entry{i}.example' for i in range(50000) for t in ('-e','d')]
    many += [f'd:k.entry{i}.example' for i in range(0,50000,5000)]
    assert set(run(many)) == set(many[-10:])
    assert run(['-d:one.org', '-4:1.2.3.4']) == []
    values = ['d:b.net', 'd:c.b.net', 'd:a.net', 'd:x.c.b.net', 'd:c.b.net',
              'd:b-b.net', '-d:x.c.b.net', 'd:f-b.net', '-d:f.net',
              '-d:test.net', 'd:s.test.net', 'd:test.net', 'd:aa.net',
              'd:example.com', '6:fd00::/8', '4:192.168.0.0/16']
    assert run(values, 0) == [
        'd:example.com', 'd:a.net', 'd:aa.net', 'd:b.net', 'd:c.b.net',
        'd:b-b.net', 'd:f-b.net', '4:192.168.0.0/16', '6:fd00::/8']
    assert run(values, 1) == [
        'd:example.com', 'd:a.net', 'd:aa.net', 'd:b.net',
        'd:b-b.net', 'd:f-b.net', '4:192.168.0.0/16', '6:fd00::/8']

    networks = ['4:192.0.2.7', '4:192.0.2.0/28', '4:192.0.2.8/29',
                '4:192.0.2.0/30', '-4:192.0.2.1', '-4:192.0.2.8/30',
                '4:192.0.2.9', '4:198.51.100.55', '-4:198.51.100.0/25']
    assert run(networks) == ['4:192.0.2.0', '4:192.0.2.2/31',
                             '4:192.0.2.4/30', '4:192.0.2.12/30']
    assert run(networks, 0) == ['4:192.0.2.0', '4:192.0.2.2/31', '4:192.0.2.4/30',
                                '4:192.0.2.7', '4:192.0.2.12/30']
    assert len(run(['6:8000::/1', '-6:ffff:ffff:ffff:ffff:ffff:ffff:ffff:ffff'])) == 127

    for version, start in ((4, '203.0.112.0'), (6, '2001:db8::')):
        root = ip.ip_address(start)
        bits = root.max_prefixlen
        rows, positive, negative = [], set(), set()
        for i in range(500):
            net = ip.ip_network((root + rng.randrange(4096), bits - rng.randrange(6)),
                                strict=False)
            excluded = rng.choice([False, False, True])
            (negative if excluded else positive).update(net)
            rows.append(('-' if excluded else '') + str(version) + ':' + str(net))
        for mode in [0, 1]:
            got = run(rows, mode)
            assert len(got) == len(set(got))
            nets = [ip.ip_network(x[2:]) for x in got]
            assert sorted(nets) == nets
            assert {a for n in nets for a in n} == positive - negative
            if mode:
                assert sum(n.num_addresses for n in nets) == len(positive - negative)

    # Over 12 runs on each side, randomized order, many cross-run duplicates.
    size = 145000
    rows = (['d:h%06d.example.org' % n for n in range(size)] +
            ['-d:h%06d.example.org' % n for n in range(0, size, 2)]) * 2
    rng.shuffle(rows)
    assert run(rows) == ['d:h%06d.example.org' % n for n in range(1, size, 2)]
    run(rows, quota=4000, error='лимит')
    run(rows, reserve=2**63, error='резерва')
    print('Merge: checks passed, including %d-row external sort.' % len(rows))
