#include "net/RelayAddress.hpp"

namespace spindle::net {

std::optional<RelayTarget> relayTarget(std::string_view setting, std::string_view builtIn) {
    const std::string_view text = setting.empty() ? builtIn : setting;
    if (text.empty()) return std::nullopt;
    RelayTarget t;
    if (looksLikeWsUrl(text)) {
        t.ws = parseWsUrl(text);
        if (!t.ws) return std::nullopt;
        return t;
    }
    t.udp = relayAddress(text, {});
    if (!t.udp) return std::nullopt;
    return t;
}

} // namespace spindle::net
