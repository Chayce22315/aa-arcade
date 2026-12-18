// The connection monitor (docs/ONLINE.md "The connection monitor"): a panel over an online room and its
// match with each device's ping and its recent history, the rollbacks, the way to the relay, and one
// overall grade. On phones a button under the corner shows and hides it.

#include <algorithm>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "input/TouchZones.hpp"
#include "menus/screens/Common.hpp"

namespace spindle::menus::screens {
namespace {

constexpr Color kMonitorAccent{0.36f, 0.86f, 0.78f, 1.0f};
constexpr Color kMonitorText{0.75f, 0.78f, 0.84f, 1.0f};
constexpr Color kQualityGood{0.4f, 0.9f, 0.5f, 1.0f};
constexpr Color kQualityFair{1.0f, 0.82f, 0.3f, 1.0f};
constexpr Color kQualityPoor{1.0f, 0.45f, 0.4f, 1.0f};
constexpr float kPanelWidthRef = 470.0f;
constexpr float kLineGap = 1.7f;               // text rows: at least this many cap heights apart
constexpr std::uint32_t kGraphCeilingMs = 250; // the history graph's top, unless a ping in it is slower

Color qualityColor(net::LinkQuality q) {
    switch (q) {
    case net::LinkQuality::Good: return kQualityGood;
    case net::LinkQuality::Fair: return kQualityFair;
    case net::LinkQuality::Poor: return kQualityPoor;
    case net::LinkQuality::Unknown: break;
    }
    return colors::kDim;
}

Color pingColor(std::optional<std::uint32_t> ms) {
    if (!ms) return colors::kOut;
    return *ms < net::kGoodPingMs ? kQualityGood : *ms < net::kFairPingMs ? kQualityFair : kQualityPoor;
}

std::string msText(std::optional<std::uint32_t> ms) { return ms ? std::format("{} ms", *ms) : std::string("- ms"); }

// Three rising bars, bottom-left at (x, y), lit by how good the ping is.
void bars(const ScreenContext& c, float x, float y, float h, std::optional<std::uint32_t> ms) {
    const int lit = !ms ? 0 : *ms < net::kGoodPingMs ? 3 : *ms < net::kFairPingMs ? 2 : 1;
    const float w = h * 0.3f, gap = h * 0.15f;
    for (int i = 0; i < 3; ++i) {
        const float bh = h * (0.4f + 0.3f * static_cast<float>(i));
        c.r.fillRect({x + static_cast<float>(i) * (w + gap), y - bh, w, bh}, i < lit ? pingColor(ms) : colors::kWhite.withAlpha(0.15f));
    }
}

// The recent pings as a line, oldest at the left; a gap where a ping was not known. Faint lines mark
// the good and fair limits.
void history(const ScreenContext& c, const Rect& r, const std::deque<std::optional<std::uint32_t>>& h) {
    c.r.fillRect(r, colors::kWhite.withAlpha(0.05f));
    std::uint32_t ceiling = kGraphCeilingMs;
    for (const auto& p : h)
        if (p) ceiling = std::max(ceiling, *p + *p / 8);
    const auto yOf = [&](std::uint32_t ms) {
        const float k = static_cast<float>(std::min(ms, ceiling)) / static_cast<float>(ceiling);
        return r.y + r.h - k * r.h;
    };
    for (const std::uint32_t limit : {net::kGoodPingMs, net::kFairPingMs})
        c.r.fillRect({r.x, yOf(limit), r.w, 1.0f}, colors::kWhite.withAlpha(0.12f));
    if (h.size() < 2) return;
    const float dx = r.w / static_cast<float>(net::NetMonitor::kHistory - 1);
    const float x0 = r.x + r.w - dx * static_cast<float>(h.size() - 1);
    const float t = std::max(1.0f, px(c, 2.0f));
    for (std::size_t i = 1; i < h.size(); ++i) {
        if (!h[i - 1] || !h[i]) continue;
        c.r.line({x0 + dx * static_cast<float>(i - 1), yOf(*h[i - 1])}, {x0 + dx * static_cast<float>(i), yOf(*h[i])}, t, pingColor(h[i]));
    }
}

std::string slotName(const arcade::OnlinePlay& o, int slot) {
    const net::OnlineClient& cl = *o.client();
    const net::Roster& r = cl.roster();
    std::string name;
    if ((r.watchers & (1u << static_cast<unsigned>(slot))) != 0) name = "watcher";
    else if (const auto st = r.stationOf(static_cast<std::uint8_t>(slot))) name = std::format("P{} {}", *st + 1, r.seats[static_cast<std::size_t>(*st)].name);
    else name = "joining";
    if (slot == cl.hostSlot()) name += "  (host)";
    return name;
}

} // namespace

void drawNetMonitor(const ScreenContext& c) {
    if (!c.monitor || !c.online || !c.online->client()) return;
    const net::NetMonitor& mon = *c.monitor;
    const net::MonitorSample& s = mon.latest();
    const arcade::OnlinePlay& o = *c.online;
    const float pad = px(c, 18.0f);
    const float cap = capPx(c, 15.0f), headCap = cap * 1.2f;
    const float step = std::max(px(c, 32.0f), cap * kLineGap);
    const float headStep = std::max(px(c, 40.0f), headCap * kLineGap);
    int peers = 0;
    for (bool p : s.present) peers += p ? 1 : 0;
    const arcade::LinkStatus link = o.link() ? o.link()->status() : arcade::LinkStatus{};
    const int lines = 3 + std::max(1, peers) + (link.lastError.empty() ? 0 : 1) + (s.inMatch ? 1 : 0);
    const float w = std::min(px(c, kPanelWidthRef), c.layout.width - 2.0f * pad);
    const float h = pad * 2.0f + headStep + step * static_cast<float>(lines - 1);
    // Top right, under the phone's corner buttons (where there are none: just in from the corner).
    const float top = c.touchUi ? c.layout.height * input::kButtonCornerHeight * 2.0f + pad : px(c, 70.0f);
    const Rect r{c.layout.width - w - pad, std::min(top, std::max(pad, c.layout.height - h - pad)), w, h};
    c.r.fillRect(r, Color{0.03f, 0.035f, 0.05f, 0.9f});
    frame(c, r, std::max(1.0f, px(c, 2.0f)), colors::kWhite.withAlpha(0.16f));
    c.r.fillRect({r.x, r.y, r.w, std::max(2.0f, px(c, 4.0f))}, kMonitorAccent);
    const float x = r.x + pad, right = r.x + r.w - pad;
    float y = r.y + pad;

    // The grade.
    const net::LinkQuality q = mon.quality();
    c.r.text("connection", {x, y}, headCap, colors::kWhite);
    c.r.text(net::qualityName(q), {right, y}, headCap, qualityColor(q), Align::Right);
    y += headStep;
    // The way to the relay.
    std::string relay = std::format("relay  {}  {}", link.kind, s.relayConnected ? "connected" : "reconnecting");
    if (link.reconnects > 0) relay += std::format("  ({} back)", link.reconnects);
    c.r.text(relay, {x, y}, fitCap(relay, (right - x) * 0.72f, cap), s.relayConnected ? kMonitorText : kQualityPoor);
    c.r.text(msText(s.relayPingMs), {right, y}, cap, pingColor(s.relayPingMs), Align::Right);
    y += step;
    if (!link.lastError.empty()) {
        const std::string err = "last error: " + link.lastError;
        c.r.text(err, {x, y}, fitCap(err, right - x, cap * 0.9f), kQualityPoor.withAlpha(0.85f));
        y += step;
    }
    // Each other device: its name, bars, ping and the last ten seconds of it.
    const float nameW = (right - x) * 0.36f, barsH = cap * 1.3f, barsW = barsH * 1.4f, msW = (right - x) * 0.2f;
    const float graphX = x + nameW + barsW + msW + cap * 0.5f, graphW = std::max(0.0f, right - graphX);
    if (peers == 0) {
        c.r.text("nobody else here yet", {x, y}, cap, colors::kOut);
        y += step;
    }
    for (int slot = 0; slot < net::kMaxPeers; ++slot) {
        if (!s.present[static_cast<std::size_t>(slot)]) continue;
        const auto ms = s.pingMs[static_cast<std::size_t>(slot)];
        const std::string name = slotName(o, slot);
        c.r.text(name, {x, y}, fitCap(name, nameW - cap * 0.5f, cap), kMonitorText);
        bars(c, x + nameW, y + cap, barsH, ms);
        c.r.text(msText(ms), {x + nameW + barsW + msW, y}, fitCap(msText(ms), msW - cap * 0.3f, cap * 0.9f), pingColor(ms), Align::Right);
        history(c, {graphX, y - cap * 0.1f, graphW, cap * 1.2f}, mon.history(slot));
        y += step;
    }
    // The match: rollbacks, the deepest, ticks skipped to keep in time.
    if (s.inMatch) {
        const std::string m = std::format("rollbacks {:.1f}/s   deepest {}   skipped {}", mon.rollbacksPerSecond(), s.deepest, s.skipped);
        c.r.text(m, {x, y}, fitCap(m, right - x, cap), kMonitorText);
        y += step;
    }
    const std::string hint = c.touchUi ? "the button hides it" : "N hides it";
    c.r.text(hint, {x, y}, cap * 0.85f, colors::kDim);
}

void drawNetInfoButton(const ScreenContext& c) {
    const float W = c.layout.width, H = c.layout.height;
    const float bw = W * input::kButtonCornerWidth, bh = H * input::kButtonCornerHeight;
    const Vec2 o{W - bw * 0.5f, bh * 1.5f};
    const float h = std::min(bw, bh) * 0.5f;
    const Color col = c.monitor ? kMonitorAccent : colors::kDim;
    // Three rising bars: the signal.
    const float w = h * 0.24f, gap = h * 0.14f, x0 = o.x - (3.0f * w + 2.0f * gap) * 0.5f;
    for (int i = 0; i < 3; ++i) {
        const float bhh = h * (0.4f + 0.3f * static_cast<float>(i));
        c.r.fillRect({x0 + static_cast<float>(i) * (w + gap), o.y + h * 0.5f - bhh, w, bhh}, col);
    }
}

} // namespace spindle::menus::screens
