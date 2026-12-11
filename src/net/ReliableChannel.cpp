#include "net/ReliableChannel.hpp"

#include <algorithm>

namespace spindle::net {

bool ReliableChannel::send(const std::vector<std::uint8_t>& message) {
    if (message.empty() || message.size() > kMaxReliableMessage) return false;
    const std::size_t fragments = (message.size() + kMaxFragmentData - 1) / kMaxFragmentData;
    if (outgoing_.size() + fragments > kReliableQueueLimit) return false;
    for (std::size_t i = 0; i < fragments; ++i) {
        Outgoing o;
        o.seq = nextSeq_++;
        o.last = i + 1 == fragments;
        const std::size_t begin = i * kMaxFragmentData;
        const std::size_t end = std::min(message.size(), begin + kMaxFragmentData);
        o.data.assign(message.begin() + static_cast<std::ptrdiff_t>(begin), message.begin() + static_cast<std::ptrdiff_t>(end));
        outgoing_.push_back(std::move(o));
    }
    return true;
}

void ReliableChannel::onPacket(const PeerPacket& p) {
    if (p.type == PeerType::Reliable) {
        onAck(p.fragment.ack);
        onFragment(p.fragment);
    } else if (p.type == PeerType::Ack) {
        onAck(p.ack);
    }
}

void ReliableChannel::onAck(std::uint32_t ack) {
    if (ack > nextSeq_) return; // acknowledges something never sent: ignore
    while (!outgoing_.empty() && outgoing_.front().seq < ack) outgoing_.pop_front();
}

void ReliableChannel::onFragment(const ReliableFragment& f) {
    ackOwed_ = true; // even for a duplicate: our earlier ACK may have been lost
    if (failed_ || f.seq < expected_ || f.seq >= expected_ + kReliableReceiveWindow) return;
    ahead_.emplace(f.seq, f);
    for (auto it = ahead_.find(expected_); it != ahead_.end(); it = ahead_.find(expected_)) {
        const ReliableFragment& frag = it->second;
        if (assembling_.size() + frag.data.size() > kMaxReliableMessage) {
            failed_ = true;
            ahead_.clear();
            assembling_.clear();
            return;
        }
        assembling_.insert(assembling_.end(), frag.data.begin(), frag.data.end());
        if (frag.last) {
            inbox_.push_back(std::move(assembling_));
            assembling_.clear();
        }
        ahead_.erase(it);
        ++expected_;
    }
}

void ReliableChannel::poll(std::uint64_t nowUs, std::vector<PeerPacket>& out) {
    bool carriedAck = false;
    std::uint32_t inFlight = 0;
    for (Outgoing& o : outgoing_) {
        if (inFlight++ >= kReliableWindow) break;
        if (o.sent && nowUs < o.sentUs + kReliableResendUs) continue;
        PeerPacket p;
        p.type = PeerType::Reliable;
        p.fragment.seq = o.seq;
        p.fragment.last = o.last;
        p.fragment.ack = expected_;
        p.fragment.data = o.data;
        out.push_back(std::move(p));
        o.sent = true;
        o.sentUs = nowUs;
        carriedAck = true;
    }
    if (ackOwed_ && !carriedAck) {
        PeerPacket p;
        p.type = PeerType::Ack;
        p.ack = expected_;
        out.push_back(p);
    }
    ackOwed_ = false;
}

std::optional<std::vector<std::uint8_t>> ReliableChannel::receive() {
    if (inbox_.empty()) return std::nullopt;
    auto m = std::move(inbox_.front());
    inbox_.pop_front();
    return m;
}

} // namespace spindle::net
