#include "relay/InProcessRelay.hpp"

namespace spindle::relay {

InProcessRelay::InProcessRelay(net::SimNetwork& net, std::uint32_t id, std::uint64_t seed, RelayLimits limits)
    : net_(net), transport_(net.open(id)), rng_(seed, 0xBE1A7u),
      rooms_(
          [this] {
              const std::uint64_t high = rng_.next(); // two statements: operand order is unspecified
              return (high << 32) | rng_.next();
          },
          limits),
      lastTickUs_(net.timeUs()) {}

void InProcessRelay::pump() {
    const std::uint64_t now = net_.timeUs();
    while (auto d = transport_->receive()) rooms_.receive(d->from, d->data, now, out_);
    if (now >= lastTickUs_ + kTickUs) {
        rooms_.tick(now, out_);
        lastTickUs_ = now;
    }
    for (const Outgoing& o : out_) transport_->send(o.to, o.data);
    out_.clear();
}

} // namespace spindle::relay
