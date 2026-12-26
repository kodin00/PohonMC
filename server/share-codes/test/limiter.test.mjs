// SPDX-License-Identifier: GPL-3.0-only

import assert from 'node:assert/strict';
import { test } from 'node:test';
import { MemoryBudget, RateLimiter, clientGroup } from '../limiter.mjs';

function clock(t) {
    let now = 1000;
    t.mock.method(performance, 'now', () => now);
    return { advance: ms => { now += ms; } };
}

test('30 requests per key in 60 seconds by default', t => {
    const time = clock(t);
    const limiter = new RateLimiter();
    for (let request = 0; request < 30; ++request)
        assert.equal(limiter.allow('GET:a'), true);
    assert.equal(limiter.allow('GET:a'), false);
    assert.equal(limiter.allow('POST:a'), true);
    assert.equal(limiter.allow('GET:b'), true);

    time.advance(59999);
    assert.equal(limiter.allow('GET:a'), false);
    time.advance(1);
    assert.equal(limiter.allow('GET:a'), true);
});

test('ended windows are forgotten', t => {
    const time = clock(t);
    const limiter = new RateLimiter();
    for (let key = 0; key < 1000; ++key)
        limiter.allow(`GET:${key}`);
    assert.equal(limiter.size, 1000);
    time.advance(60000);
    limiter.allow('GET:new');
    assert.equal(limiter.size, 1);
});

test('memory stays bounded; the oldest window goes first', t => {
    clock(t);
    const limiter = new RateLimiter({ limit: 1, maxKeys: 3 });
    for (const key of ['a', 'b', 'c', 'd'])
        assert.equal(limiter.allow(key), true);
    assert.equal(limiter.size, 3);
    assert.equal(limiter.allow('d'), false);
    assert.equal(limiter.allow('b'), false);
    assert.equal(limiter.allow('a'), true);
    assert.equal(limiter.size, 3);
});

test('IPv4 counts per address, IPv6 per /64', () => {
    assert.equal(clientGroup('192.0.2.1'), '192.0.2.1');
    assert.equal(clientGroup('::ffff:192.0.2.1'), '192.0.2.1');
    assert.equal(clientGroup('::ffff:c000:201'), '192.0.2.1');

    const group = clientGroup('2001:db8:1:2:3:4:5:6');
    assert.equal(group, '2001:db8:1:2::/64');
    for (const same of ['2001:DB8:1:2::', '2001:0db8:0001:0002::1', '2001:db8:1:2:ffff:ffff:ffff:ffff', '2001:db8:1:2::192.0.2.1'])
        assert.equal(clientGroup(same), group);
    for (const other of ['2001:db8:1:3::1', '2001:db8:1::2', '2001:db8::1:2:0:0:1'])
        assert.notEqual(clientGroup(other), group);
    assert.equal(clientGroup('::1'), '0:0:0:0::/64');
    assert.equal(clientGroup('2001:db8::'), '2001:db8:0:0::/64');
});

test('anything but one valid address shares a bucket', () => {
    for (const value of [null, undefined, '', 'localhost', '192.0.2.1, 192.0.2.2', '192.0.2.1:80', '[2001:db8::1]', 'fe80::1%eth0', '192.0.2.256'])
        assert.equal(clientGroup(value), 'unknown');
});

test('a cost counts as that many units', t => {
    const time = clock(t);
    const quota = new RateLimiter({ limit: 10, period: 1000 });
    assert.equal(quota.allow('a', 6), true);
    assert.equal(quota.allow('a', 4), true);
    assert.equal(quota.allow('a', 1), false);
    assert.equal(quota.allow('b', 11), false);
    time.advance(1000);
    assert.equal(quota.allow('a', 10), true);
});

test('memory budget: a limit for everyone and one per client', () => {
    const budget = new MemoryBudget({ total: 10, perClient: 6 });
    assert.equal(budget.take('a', 6), true);
    assert.equal(budget.take('a', 1), false);
    assert.equal(budget.take('b', 5), false);
    assert.equal(budget.take('b', 4), true);
    assert.equal(budget.used, 10);
    budget.release('a', 6);
    assert.equal(budget.take('b', 2), true);
    budget.release('b', 6);
    assert.equal(budget.used, 0);
});

test('hasRoom counts nothing', t => {
    const time = clock(t);
    const quota = new RateLimiter({ limit: 10, period: 1000 });
    assert.equal(quota.hasRoom('a', 11), false);
    assert.equal(quota.hasRoom('a', 10), true);
    quota.allow('a', 6);
    assert.equal(quota.hasRoom('a', 5), false);
    assert.equal(quota.hasRoom('a', 4), true);
    time.advance(1000);
    assert.equal(quota.hasRoom('a', 10), true);
});
