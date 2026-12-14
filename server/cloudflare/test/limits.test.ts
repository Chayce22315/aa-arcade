import assert from "node:assert/strict";
import { test } from "node:test";
import { Bucket, RequestLimiter } from "../src/limits.ts";

test("a bucket starts full and refills with time", () => {
  const b = new Bucket();
  for (let i = 0; i < 5; i++) assert.ok(b.take(0, 200, 1000));
  assert.ok(!b.take(0, 200, 1000));
  assert.ok(!b.take(100, 200, 1000));
  assert.ok(b.take(200, 200, 1000));
  assert.ok(b.take(10_000, 1000, 1000)); // refills to the cap, never past it
  assert.ok(!b.take(10_000, 1, 1000));
});

test("five rooms a minute per address, then one every 12 seconds", () => {
  const l = new RequestLimiter();
  for (let i = 0; i < 5; i++) assert.ok(l.allow("a", "create", 1000));
  assert.ok(!l.allow("a", "create", 1000));
  assert.ok(l.allow("b", "create", 1000)); // per address
  assert.ok(l.allow("a", "join", 1000)); // per kind
  assert.ok(!l.allow("a", "create", 12_999));
  assert.ok(l.allow("a", "create", 13_000));
});

test("joins are slowed after ten a minute, rejoins after thirty", () => {
  const l = new RequestLimiter();
  for (let i = 0; i < 10; i++) assert.ok(l.allow("a", "join", 0));
  assert.ok(!l.allow("a", "join", 0));
  for (let i = 0; i < 30; i++) assert.ok(l.allow("a", "rejoin", 0));
  assert.ok(!l.allow("a", "rejoin", 0));
});

test("memory stays bounded: the least recent address goes first", () => {
  const l = new RequestLimiter({ createsPerMinute: 1, joinsPerMinute: 1, rejoinsPerMinute: 1, maxAddresses: 3 });
  assert.ok(l.allow("a", "create", 0));
  assert.ok(l.allow("b", "create", 0));
  assert.ok(l.allow("c", "create", 0));
  assert.ok(!l.allow("a", "create", 0)); // a is now the most recent
  assert.ok(l.allow("d", "create", 0)); // b goes
  assert.equal(l.size, 3);
  assert.ok(l.allow("b", "create", 0)); // forgotten, so fresh again (c went)
  assert.ok(!l.allow("a", "create", 0));
});
