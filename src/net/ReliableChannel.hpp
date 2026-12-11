#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

#include "net/Protocol.hpp"

// Ordered, reliable messages between two devices over the relay's unreliable DATA: messages are cut into
// fragments of at most kMaxFragmentData bytes, numbered, resent until acknowledged (cumulative acks) and
// put back together in order on the other side. The lobby talks over it.
namespace spindle::net {

inline constexpr std::size_t kMaxReliableMessage = 64 * 1024;
inline constexpr std::uint64_t kReliableResendUs = 200'000;
inline constexpr std::uint32_t kReliableWindow = 32;        // fragments in flight
inline constexpr std::uint32_t kReliableReceiveWindow = 64; // fragments buffered ahead of a gap
inline constexpr std::size_t kReliableQueueLimit = 1024;    // fragments waiting to be sent

class ReliableChannel {
public:
    // Queues a message; false when it is empty, too big or the queue is full.
    bool send(const std::vector<std::uint8_t>& message);
    // Feeds packets from the other side (other peer packet types are ignored).
    void onPacket(const PeerPacket& p);
    // The packets to send now: new fragments, overdue resends, and a bare ACK when one is owed.
    void poll(std::uint64_t nowUs, std::vector<PeerPacket>& out);
    // The next complete message, in order.
    std::optional<std::vector<std::uint8_t>> receive();

    // The other side broke the protocol (an oversized message): drop it.
    bool failed() const { return failed_; }
    // Everything sent has been acknowledged.
    bool idle() const { return outgoing_.empty(); }
    std::size_t queued() const { return outgoing_.size(); }

private:
    struct Outgoing {
        std::uint32_t seq = 0;
        bool last = false;
        std::vector<std::uint8_t> data;
        std::uint64_t sentUs = 0;
        bool sent = false;
    };
    void onFragment(const ReliableFragment& f);
    void onAck(std::uint32_t ack);

    std::uint32_t nextSeq_ = 0;  // ours
    std::uint32_t expected_ = 0; // theirs: the next fragment we need
    std::deque<Outgoing> outgoing_;
    std::map<std::uint32_t, ReliableFragment> ahead_;
    std::vector<std::uint8_t> assembling_;
    std::deque<std::vector<std::uint8_t>> inbox_;
    bool ackOwed_ = false;
    bool failed_ = false;
};

} // namespace spindle::net
