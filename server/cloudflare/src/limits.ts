// Token buckets (the same rule as server/relay/RelayRooms.cpp's Bucket, in milliseconds): a bucket
// starts full, refills with time up to its cap, and each event takes a fixed cost from it.

export class Bucket {
  private credit = 0;
  private last = 0;
  private primed = false;

  take(nowMs: number, cost: number, cap: number): boolean {
    if (!this.primed) {
      this.primed = true;
      this.credit = cap;
    } else if (nowMs > this.last) {
      this.credit = Math.min(cap, this.credit + (nowMs - this.last));
    }
    this.last = Math.max(this.last, nowMs);
    if (this.credit < cost) return false;
    this.credit -= cost;
    return true;
  }
}

export type RequestKind = "create" | "join" | "rejoin";

export interface RequestLimits {
  createsPerMinute: number;
  joinsPerMinute: number;
  rejoinsPerMinute: number; // a dropped connection coming back to its seat
  maxAddresses: number; // bounded memory; the oldest address is forgotten first
}

export const DEFAULT_REQUEST_LIMITS: RequestLimits = {
  createsPerMinute: 5,
  joinsPerMinute: 10,
  rejoinsPerMinute: 30,
  maxAddresses: 10_000,
};

const MINUTE_MS = 60_000;

// Per-address limits on opening rooms, joining them and coming back to them. A Worker keeps one per
// isolate, so it is a speed bump for code guessing, not a hard global limit.
export class RequestLimiter {
  private readonly limits: RequestLimits;
  private readonly addresses = new Map<string, Record<RequestKind, Bucket>>();

  constructor(limits: RequestLimits = DEFAULT_REQUEST_LIMITS) {
    this.limits = limits;
  }

  allow(address: string, kind: RequestKind, nowMs: number): boolean {
    let buckets = this.addresses.get(address);
    if (buckets) {
      this.addresses.delete(address); // most recently used goes last
    } else {
      buckets = { create: new Bucket(), join: new Bucket(), rejoin: new Bucket() };
      while (this.addresses.size >= this.limits.maxAddresses) {
        const oldest = this.addresses.keys().next();
        if (oldest.done) break;
        this.addresses.delete(oldest.value);
      }
    }
    this.addresses.set(address, buckets);
    const perMinute =
      kind === "create" ? this.limits.createsPerMinute : kind === "join" ? this.limits.joinsPerMinute : this.limits.rejoinsPerMinute;
    return buckets[kind].take(nowMs, MINUTE_MS / Math.max(1, perMinute), MINUTE_MS);
  }

  get size(): number {
    return this.addresses.size;
  }
}
