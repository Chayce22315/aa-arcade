#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Little-endian byte packing for network packets. The reader never reads past its input: any short or
// malformed field clears ok() and every later read returns zero/empty, so a decoder checks ok() once
// at the end instead of after every field.
namespace spindle::net {

class ByteWriter {
public:
    void u8(std::uint8_t v) { buf_.push_back(v); }
    void u16(std::uint16_t v) {
        for (int i = 0; i < 2; ++i) buf_.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) buf_.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void u64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) buf_.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void bytes(std::span<const std::uint8_t> b) { buf_.insert(buf_.end(), b.begin(), b.end()); }
    void raw(std::string_view s) { buf_.insert(buf_.end(), s.begin(), s.end()); }
    // A string with a 16-bit length prefix (callers cap the length first).
    void str16(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        raw(s);
    }
    // A blob with a 32-bit length prefix.
    void blob32(std::string_view s) {
        u32(static_cast<std::uint32_t>(s.size()));
        raw(s);
    }
    void padTo(std::size_t size) {
        if (buf_.size() < size) buf_.resize(size, 0);
    }
    std::size_t size() const { return buf_.size(); }
    std::vector<std::uint8_t>& data() { return buf_; }
    std::vector<std::uint8_t> take() { return std::move(buf_); }

private:
    std::vector<std::uint8_t> buf_;
};

class ByteReader {
public:
    explicit ByteReader(std::span<const std::uint8_t> data) : data_(data) {}

    std::uint8_t u8() {
        if (!need(1)) return 0;
        return data_[pos_++];
    }
    std::uint16_t u16() {
        if (!need(2)) return 0;
        std::uint16_t v = 0;
        for (int i = 0; i < 2; ++i) v = static_cast<std::uint16_t>(v | (static_cast<std::uint16_t>(data_[pos_++]) << (8 * i)));
        return v;
    }
    std::uint32_t u32() {
        if (!need(4)) return 0;
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(data_[pos_++]) << (8 * i);
        return v;
    }
    std::uint64_t u64() {
        if (!need(8)) return 0;
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<std::uint64_t>(data_[pos_++]) << (8 * i);
        return v;
    }
    std::span<const std::uint8_t> bytes(std::size_t n) {
        if (!need(n)) return {};
        const auto out = data_.subspan(pos_, n);
        pos_ += n;
        return out;
    }
    std::string str16(std::size_t maxLength) {
        const std::size_t n = u16();
        if (n > maxLength) return fail(), std::string();
        const auto b = bytes(n);
        return std::string(b.begin(), b.end());
    }
    std::string blob32(std::size_t maxLength) {
        const std::size_t n = u32();
        if (n > maxLength) return fail(), std::string();
        const auto b = bytes(n);
        return std::string(b.begin(), b.end());
    }
    std::span<const std::uint8_t> rest() {
        const auto out = data_.subspan(pos_);
        pos_ = data_.size();
        return out;
    }
    std::size_t remaining() const { return data_.size() - pos_; }
    bool ok() const { return ok_; }
    // ok() and nothing left over: a packet with trailing junk is malformed too.
    bool done() const { return ok_ && pos_ == data_.size(); }
    void fail() { ok_ = false; }

private:
    bool need(std::size_t n) {
        if (!ok_ || data_.size() - pos_ < n) {
            ok_ = false;
            return false;
        }
        return true;
    }
    std::span<const std::uint8_t> data_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace spindle::net
