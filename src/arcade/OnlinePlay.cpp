#include "arcade/OnlinePlay.hpp"

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

#include "engine/Log.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/StateHash.hpp"
#include "net/Protocol.hpp"
#include "net/RelayAddress.hpp"

namespace spindle::arcade {

// ------------------------------------------------------------------ pure pieces

std::string_view emoteText(net::Emote e) {
    switch (e) {
    case net::Emote::GoodGame: return "gg";
    case net::Emote::Wow: return "nice!";
    case net::Emote::Oops: return "oof";
    case net::Emote::Hello: return ":3";
    }
    return "";
}

std::string_view closeMessage(net::CloseReason reason) {
    switch (reason) {
    case net::CloseReason::None:
    case net::CloseReason::Left: return "";
    case net::CloseReason::RelayUnreachable: return "can't reach the online server - check the connection";
    case net::CloseReason::NoSuchRoom: return "no room with that code";
    case net::CloseReason::RoomFull: return "that room is full";
    case net::CloseReason::RateLimited: return "too many tries - wait a moment";
    case net::CloseReason::ServerFull: return "the online server is full - try again soon";
    case net::CloseReason::BadVersion: return "this version of spindle can't use that server - update it";
    case net::CloseReason::BuildMismatch: return "that room plays a different version of spindle";
    case net::CloseReason::MatchRunning: return "that room is in a match - try again after it";
    case net::CloseReason::HostLeft: return "the host left";
    case net::CloseReason::RoomExpired: return "the room closed after a long quiet spell";
    case net::CloseReason::RelayShutdown: return "the online server is restarting - try again soon";
    case net::CloseReason::HostSilent: return "lost the host";
    case net::CloseReason::Dropped: return "your connection dropped - you left the match";
    case net::CloseReason::ProtocolError: return "something went wrong talking to the room";
    }
    return "";
}

std::optional<std::string> relayProblem(std::string_view setting, std::string_view builtIn) {
    if (setting.empty() && builtIn.empty()) return std::string(kNotSetUpMessage);
    if (!net::relayTarget(setting, builtIn)) return std::format("the online server \"{}\" isn't an address", setting.empty() ? builtIn : setting);
    return std::nullopt;
}

std::vector<gameplay::ModeId> onlineModes(const std::vector<gameplay::ModeId>& enabled, int players) {
    std::vector<gameplay::ModeId> out;
    for (gameplay::ModeId m : enabled) {
        const gameplay::ModeRules r = gameplay::modeRules(m);
        if (r.levelPack || (r.teams && players != gameplay::kMaxStations)) continue;
        out.push_back(m);
    }
    if (out.empty()) out.push_back(gameplay::ModeId::Battle);
    return out;
}

gameplay::ModeId pickOnlineMode(const net::Roster& roster, const std::vector<gameplay::ModeId>& modes, scripting::Pcg32& rng) {
    if (modes.empty()) return gameplay::ModeId::Battle;
    std::vector<int> counts(modes.size(), 0);
    for (const net::Seat& seat : roster.seats) {
        if (seat.kind != net::SeatKind::Human || seat.vote < 0) continue;
        const auto it = std::find(modes.begin(), modes.end(), static_cast<gameplay::ModeId>(seat.vote));
        if (it != modes.end()) ++counts[static_cast<std::size_t>(it - modes.begin())];
    }
    const int best = *std::max_element(counts.begin(), counts.end());
    std::vector<std::size_t> tied;
    for (std::size_t i = 0; i < counts.size(); ++i)
        if (counts[i] == best) tied.push_back(i);
    return modes[tied[static_cast<std::size_t>(rng.range(0, static_cast<std::int64_t>(tied.size()) - 1))]];
}

players::Lineup onlineLineup(const net::Roster& roster, int localStation) {
    players::Lineup l;
    l.mode = players::GameMode::Multiplayer;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        const auto i = static_cast<std::size_t>(s);
        switch (roster.seats[i].kind) {
        case net::SeatKind::Empty: l.seats[i] = players::SeatKind::Empty; break;
        case net::SeatKind::Cpu:
            l.seats[i] = players::SeatKind::Bot;
            ++l.bots;
            break;
        case net::SeatKind::Human:
            l.seats[i] = s == localStation ? players::SeatKind::Human : players::SeatKind::Remote;
            if (s == localStation) ++l.humans;
            break;
        }
    }
    return l;
}

config::Difficulty cpuDifficulty(std::uint8_t level) { return static_cast<config::Difficulty>(std::min<int>(level, kCpuLevels - 1)); }

std::string_view cpuLevelName(std::uint8_t level) { return config::difficultyName(cpuDifficulty(level)); }

int pingBars(std::optional<std::uint32_t> ms) {
    if (!ms) return 0;
    if (*ms < 90) return 3;
    if (*ms < 180) return 2;
    return 1;
}

std::vector<KeypadKey> codeKeypad() {
    std::vector<KeypadKey> keys;
    for (std::size_t i = 0; i < net::kCodeAlphabet.size(); ++i) keys.push_back({KeyAction::Type, net::kCodeAlphabet[i], net::kCodeAlphabet.substr(i, 1)});
    keys.push_back({KeyAction::Paste, 0, "paste"});
    keys.push_back({KeyAction::Erase, 0, "del"});
    keys.push_back({KeyAction::Done, 0, "join"});
    return keys;
}

std::vector<KeypadKey> nameKeypad() {
    std::vector<KeypadKey> keys;
    for (std::size_t i = 0; i < kNameChars.size(); ++i) keys.push_back({KeyAction::Type, kNameChars[i], kNameChars.substr(i, 1)});
    keys.push_back({KeyAction::Erase, 0, "del"});
    keys.push_back({KeyAction::Done, 0, "done"});
    return keys;
}

std::string filterCodeText(std::string_view text) {
    std::string out;
    for (char ch : text) {
        const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        if (net::kCodeAlphabet.find(up) == std::string_view::npos) continue;
        out.push_back(up);
        if (out.size() == net::kCodeLength) break;
    }
    return out;
}

std::unique_ptr<OnlineLink> makeRelayLink(const OnlineSetup& setup, std::string& why) {
    if (auto problem = relayProblem(setup.relaySetting, setup.builtInRelay)) {
        why = *problem;
        return nullptr;
    }
    const net::RelayTarget target = *net::relayTarget(setup.relaySetting, setup.builtInRelay);
    if (target.ws) return std::make_unique<WsLink>(*target.ws);
    return std::make_unique<UdpLink>(*target.udp);
}

// ------------------------------------------------------------------ the flow

OnlinePlay::OnlinePlay(ArcadeMachine& arcade, gameplay::LevelProvider& levels, BotFactory bots, std::uint64_t seed)
    : arcade_(arcade), cache_(levels), botFactory_(std::move(bots)), rng_(seed) {}

OnlinePlay::~OnlinePlay() {
    // The cabinet may still show this room's match: it must not outlive the session.
    if (arcade_.linked()) arcade_.showOnlineMenu();
    client_.reset();
}

void OnlinePlay::configure(OnlineSetup setup) {
    setup_ = std::move(setup);
    if (page_ == OnlinePage::Menu) build();
}

bool OnlinePlay::open() {
    if (isOpen() || !arcade_.enterOnline()) return false;
    refreshModes();
    goTo(OnlinePage::Menu);
    sound(audio::SoundId::MenuSelect);
    log::info("online: menu opened");
    return true;
}

bool OnlinePlay::takesMenuInput() const { return page_ != OnlinePage::Closed && page_ != OnlinePage::Match; }

void OnlinePlay::goTo(OnlinePage p) {
    page_ = p;
    pageTime_ = 0.0;
    phoneEmotes_ = false;
    build();
}

void OnlinePlay::build() {
    switch (page_) {
    case OnlinePage::Menu: buildMenu(); break;
    case OnlinePage::Lobby: buildLobby(); break;
    case OnlinePage::Results: buildResults(); break;
    case OnlinePage::Name:
        keys_ = nameKeypad();
        menu_ = {};
        break;
    case OnlinePage::Code:
        keys_ = codeKeypad();
        menu_ = {};
        break;
    case OnlinePage::Connecting: {
        menus::MenuItem cancel;
        cancel.label = "cancel";
        cancel.activate = [this] { leaveRoom(); };
        menu_ = menus::MenuPage("connecting", {std::move(cancel)});
        break;
    }
    case OnlinePage::Match:
    case OnlinePage::Closed: menu_ = {}; break;
    }
}

namespace {
menus::MenuItem action(std::string label, std::function<void()> fn) {
    menus::MenuItem m;
    m.label = std::move(label);
    m.activate = std::move(fn);
    return m;
}
} // namespace

void OnlinePlay::buildMenu() {
    const int keep = menu_.title() == "play online" ? menu_.selected() : 0;
    std::vector<menus::MenuItem> rows;
    rows.push_back(action("host a room", [this] { startRoom(Pending::Host); }));
    rows.push_back(action("join a room", [this] {
        entry_.clear();
        keyCursor_ = 0;
        watchCode_ = false;
        goTo(OnlinePage::Code);
    }));
    rows.push_back(action("watch a room", [this] {
        entry_.clear();
        keyCursor_ = 0;
        watchCode_ = true;
        goTo(OnlinePage::Code);
    }));
    menus::MenuItem name = action("your name", [this] {
        entry_ = setup_.name;
        keyCursor_ = 0;
        goTo(OnlinePage::Name);
    });
    name.value = [this] { return setup_.name.empty() ? std::string("P1 - P4") : setup_.name; };
    rows.push_back(std::move(name));
    menus::MenuItem back = action("back", [this] { close(); });
    back.separatorBefore = true;
    rows.push_back(std::move(back));
    menu_ = menus::MenuPage("play online", std::move(rows));
    menu_.select(keep);
}

void OnlinePlay::buildLobby() {
    const int keep = menu_.title() == "room" ? menu_.selected() : 0;
    std::vector<menus::MenuItem> rows;
    if (watching()) { // a watcher: no seat, no vote, nothing to say
        menus::MenuItem status;
        status.label = "watching";
        status.enabled = false;
        status.value = [this] {
            if (!client_ || !client_->watchAccepted()) return std::string("asking the host");
            const int n = client_->roster().occupied();
            return std::format("{} player{}, the host starts", n, n == 1 ? "" : "s");
        };
        rows.push_back(std::move(status));
        menus::MenuItem copy = action("copy code", [this] {
            if (!client_) return;
            events_.push_back({OnlineEventType::Copy, audio::SoundId::MenuSelect, client_->code()});
            showBanner("code copied");
        });
        copy.separatorBefore = true;
        rows.push_back(std::move(copy));
        rows.push_back(action("leave room", [this] { leaveRoom(); }));
        menu_ = menus::MenuPage("room", std::move(rows));
        menu_.select(std::max(1, keep));
        return;
    }
    const bool host = hosting();
    menus::MenuItem vote;
    vote.label = "vote";
    vote.value = [this] {
        if (modes_.empty()) return std::string();
        const gameplay::ModeId m = modes_[static_cast<std::size_t>(voteIndex_)];
        const int players = client_ ? client_->roster().occupied() : 0;
        const bool allowed = !gameplay::modeRules(m).teams || players == gameplay::kMaxStations;
        return std::string(gameplay::modeName(m)) + (allowed ? "" : " (needs 4)");
    };
    vote.adjust = [this](int d) {
        const int n = static_cast<int>(modes_.size());
        if (n == 0) return;
        voteIndex_ = ((voteIndex_ + d) % n + n) % n;
        castVote();
    };
    vote.activate = [this] { castVote(); };
    rows.push_back(std::move(vote));
    if (host && client_) {
        const int me = localStation();
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            if (s == me) continue;
            menus::MenuItem seat;
            seat.label = std::format("P{}", s + 1);
            const net::Seat& now = client_->roster().seats[static_cast<std::size_t>(s)];
            seat.enabled = now.kind != net::SeatKind::Human;
            seat.value = [this, s] {
                const net::Seat& st = client_->roster().seats[static_cast<std::size_t>(s)];
                switch (st.kind) {
                case net::SeatKind::Empty: return std::string("open");
                case net::SeatKind::Cpu: return std::format("cpu {}", cpuLevelName(st.level));
                case net::SeatKind::Human: return st.name;
                }
                return std::string();
            };
            // open -> cpu easy -> normal -> hard -> expert -> open
            seat.adjust = [this, s](int d) {
                if (!client_) return;
                const net::Seat& st = client_->roster().seats[static_cast<std::size_t>(s)];
                if (st.kind == net::SeatKind::Human) return;
                int at = st.kind == net::SeatKind::Cpu ? static_cast<int>(st.level) : -1;
                at = ((at + 1 + d) % (kCpuLevels + 1) + kCpuLevels + 1) % (kCpuLevels + 1) - 1;
                client_->setCpuSeat(s, at >= 0, static_cast<std::uint8_t>(std::max(0, at)));
                buildLobby();
            };
            if (s == (me == 0 ? 1 : 0)) seat.separatorBefore = true;
            rows.push_back(std::move(seat));
        }
    }
    if (host && !presets_.empty()) { // the room's rules: the cabinet's (and the vote), or a preset
        menus::MenuItem rules;
        rules.label = "rules";
        rules.separatorBefore = true;
        rules.value = [this] {
            const MatchPreset* p = roomPreset();
            if (!p) return std::string("the cabinet's");
            const int players = client_ ? client_->roster().occupied() : 0;
            const gameplay::ModeRules mr = gameplay::modeRules(p->mode);
            const char* why = mr.levelPack ? ", not online" : mr.teams && players != gameplay::kMaxStations ? ", needs 4" : "";
            return std::format("{} ({}{})", p->name, gameplay::modeName(p->mode), why);
        };
        rules.adjust = [this](int d) {
            const int n = static_cast<int>(presets_.size()) + 1;
            const int at = roomPreset_ ? static_cast<int>(*roomPreset_) + 1 : 0;
            const int next = ((at + d) % n + n) % n;
            if (next == 0)
                roomPreset_.reset();
            else
                roomPreset_ = static_cast<std::size_t>(next - 1);
            sound(audio::SoundId::MenuSelect);
        };
        rows.push_back(std::move(rules));
    }
    menus::MenuItem say;
    say.label = "say";
    say.value = [this] { return std::string(emoteText(kEmoteOrder[static_cast<std::size_t>(emoteChoice_)])); };
    say.adjust = [this](int d) { moveEmote(d); };
    say.activate = [this] { sendChosenEmote(); };
    say.separatorBefore = true;
    rows.push_back(std::move(say));
    rows.push_back(action("copy code", [this] {
        if (!client_) return;
        events_.push_back({OnlineEventType::Copy, audio::SoundId::MenuSelect, client_->code()});
        showBanner("code copied");
    }));
    if (setup_.share)
        rows.push_back(action("share code", [this] {
            if (!client_) return;
            events_.push_back({OnlineEventType::Share, audio::SoundId::MenuSelect, std::format("come play spindle with me! room code {}", client_->code())});
        }));
    if (host) {
        menus::MenuItem start = action("start", [this] { hostStart(); });
        start.value = [this] {
            if (!client_) return std::string();
            const net::Roster& r = client_->roster();
            if (r.occupied() < 2) return std::string("needs 2 players");
            int voted = 0;
            for (const net::Seat& s : r.seats)
                if (s.kind == net::SeatKind::Human && s.ready) ++voted;
            return std::format("{} of {} voted", voted, r.humans());
        };
        start.enabled = client_ && client_->roster().occupied() >= 2;
        start.separatorBefore = true;
        rows.push_back(std::move(start));
    }
    menus::MenuItem leave = action("leave room", [this] { leaveRoom(); });
    leave.separatorBefore = !host;
    rows.push_back(std::move(leave));
    menu_ = menus::MenuPage("room", std::move(rows));
    menu_.select(keep);
}

void OnlinePlay::buildResults() {
    std::vector<menus::MenuItem> rows;
    if (hosting()) {
        rows.push_back(action("rematch", [this] { rematch(); }));
        rows.push_back(action("back to the room", [this] { backToRoom(); }));
    }
    rows.push_back(action("leave room", [this] { leaveRoom(); }));
    menu_ = menus::MenuPage("results", std::move(rows));
}

// ---- menu input

// A row's callback runs from a copy: it may rebuild the page (and so the row) while it runs.
void OnlinePlay::runRow(int row, int dir) {
    if (row < 0 || row >= static_cast<int>(menu_.items().size())) return;
    const menus::MenuItem& item = menu_.items()[static_cast<std::size_t>(row)];
    if (!item.enabled) return;
    if (dir != 0 || !item.activate) {
        if (!item.adjust) return;
        const auto fn = item.adjust;
        sound(audio::SoundId::MenuMove);
        fn(dir != 0 ? dir : 1);
        return;
    }
    const auto fn = item.activate;
    sound(audio::SoundId::MenuSelect);
    fn();
}

void OnlinePlay::move(int dir) {
    if (page_ == OnlinePage::Name || page_ == OnlinePage::Code) return moveKey(0, dir);
    if (menu_.move(dir)) sound(audio::SoundId::MenuMove);
}

void OnlinePlay::adjust(int dir) {
    if (page_ == OnlinePage::Name || page_ == OnlinePage::Code) return moveKey(dir, 0);
    runRow(menu_.selected(), dir);
}

void OnlinePlay::select() {
    if (page_ == OnlinePage::Name || page_ == OnlinePage::Code) return pressKey(keyCursor_);
    runRow(menu_.selected(), 0);
}

void OnlinePlay::back() {
    switch (page_) {
    case OnlinePage::Closed:
    case OnlinePage::Match: return;
    case OnlinePage::Menu:
        sound(audio::SoundId::MenuBack);
        close();
        return;
    case OnlinePage::Name:
    case OnlinePage::Code:
        if (!entry_.empty()) return erase();
        sound(audio::SoundId::MenuBack);
        goTo(OnlinePage::Menu);
        return;
    case OnlinePage::Connecting:
    case OnlinePage::Lobby:
    case OnlinePage::Results:
        sound(audio::SoundId::MenuBack);
        leaveRoom();
        return;
    }
}

void OnlinePlay::tapRow(int row, RowTap where) {
    if (row < 0 || row >= static_cast<int>(menu_.items().size())) return;
    const menus::MenuItem& item = menu_.items()[static_cast<std::size_t>(row)];
    if (!item.enabled) return;
    menu_.select(row);
    // A value row steps (down from its value's left half); an action row runs.
    const bool step = item.adjust && item.value && (where != RowTap::Label || !item.activate);
    runRow(row, step ? (where == RowTap::ValueLeft ? -1 : 1) : 0);
}

void OnlinePlay::moveKey(int dx, int dy) {
    const int n = static_cast<int>(keys_.size());
    if (n == 0) return;
    const int cols = keyColumns();
    int k = keyCursor_;
    if (dx != 0) {
        k = ((k + dx) % n + n) % n;
    } else if (dy != 0) {
        k += dy * cols;
        if (k >= n) k = keyCursor_ % cols;                      // off the bottom: back to the top row
        if (k < 0) k = std::min(n - 1, (n - 1) / cols * cols + keyCursor_ % cols); // off the top: the last row
    }
    if (k != keyCursor_) sound(audio::SoundId::MenuMove);
    keyCursor_ = k;
}

void OnlinePlay::pressKey(int index) {
    if (index < 0 || index >= static_cast<int>(keys_.size())) return;
    keyCursor_ = index;
    const KeypadKey key = keys_[static_cast<std::size_t>(index)];
    switch (key.action) {
    case KeyAction::Type: typeChar(key.ch); break;
    case KeyAction::Erase: erase(); break;
    case KeyAction::Paste: events_.push_back({OnlineEventType::Paste, audio::SoundId::MenuSelect, {}}); break;
    case KeyAction::Done:
        if (page_ == OnlinePage::Name) {
            setup_.name = entry_;
            events_.push_back({OnlineEventType::SaveName, audio::SoundId::MenuSelect, entry_});
            sound(audio::SoundId::MenuSelect);
            goTo(OnlinePage::Menu);
        } else if (page_ == OnlinePage::Code) {
            if (entry_.size() != net::kCodeLength) {
                sound(audio::SoundId::MenuBack);
                showBanner(std::format("a room code has {} letters", net::kCodeLength), true);
                return;
            }
            sound(audio::SoundId::MenuSelect);
            joinCode_ = entry_;
            startRoom(watchCode_ ? Pending::Watch : Pending::Join);
        }
        break;
    }
}

void OnlinePlay::typeChar(char c) {
    const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (page_ == OnlinePage::Code) {
        if (net::kCodeAlphabet.find(up) == std::string_view::npos || entry_.size() >= net::kCodeLength) return;
        entry_.push_back(up);
        sound(audio::SoundId::LetterShot);
        // Six letters: the cursor waits on "join".
        if (entry_.size() == net::kCodeLength) keyCursor_ = static_cast<int>(keys_.size()) - 1;
    } else if (page_ == OnlinePage::Name) {
        if (kNameChars.find(up) == std::string_view::npos || entry_.size() >= net::kMaxNameLength) return;
        entry_.push_back(up);
        sound(audio::SoundId::LetterShot);
    }
}

void OnlinePlay::erase() {
    if ((page_ != OnlinePage::Code && page_ != OnlinePage::Name) || entry_.empty()) return;
    entry_.pop_back();
    sound(audio::SoundId::MenuBack);
}

void OnlinePlay::paste(std::string_view text) {
    if (page_ != OnlinePage::Code) return;
    const std::string code = filterCodeText(text);
    if (code.empty()) {
        showBanner("no room code to paste", true);
        sound(audio::SoundId::MenuBack);
        return;
    }
    entry_ = code;
    sound(audio::SoundId::LetterShot);
    if (entry_.size() == net::kCodeLength) keyCursor_ = static_cast<int>(keys_.size()) - 1;
}

// ---- rooms

void OnlinePlay::startRoom(Pending what) {
    std::string why;
    std::unique_ptr<OnlineLink> link = linkFactory_ ? linkFactory_(setup_, why) : makeRelayLink(setup_, why);
    if (!link) {
        log::info("online: cannot start: {}", why);
        showBanner(why.empty() ? std::string(kNotSetUpMessage) : why, true);
        sound(audio::SoundId::MenuBack);
        return;
    }
    endRoom();
    banner_.reset(); // an old "no room with that code" does not follow into the next attempt
    link_ = std::move(link);
    pending_ = what;
    joining_ = what != Pending::Host;
    watchCode_ = what == Pending::Watch;
    goTo(OnlinePage::Connecting);
    log::info("online: {} ...", what == Pending::Host ? "opening a room" : (what == Pending::Watch ? "watching " : "joining ") + joinCode_);
}

void OnlinePlay::openClient() {
    net::ClientConfig c;
    c.relay = link_->relay();
    c.build = setup_.build;
    c.name = setup_.name;
    c.seed = (static_cast<std::uint64_t>(rng_.next()) << 32) | rng_.next() | 1u;
    c.inputSendUs = link_->inputSendUs();
    client_ = std::make_unique<net::OnlineClient>(*link_->transport(), c);
    if (pending_ == Pending::Host)
        client_->host(nowUs_);
    else if (pending_ == Pending::Watch)
        client_->watch(joinCode_, nowUs_);
    else
        client_->join(joinCode_, nowUs_);
    pending_ = Pending::None;
}

void OnlinePlay::endRoom() {
    client_.reset();
    link_.reset();
    pending_ = Pending::None;
    linkedSession_ = nullptr;
    for (auto& b : bots_) b.reset();
    pops_.clear();
    lastRoster_ = {};
    matchDone_ = false;
    phoneEmotes_ = false;
}

void OnlinePlay::leaveRoom() {
    // An unfinished match counts for nothing; the cabinet stops showing it before the session goes.
    arcade_.showOnlineMenu();
    if (client_) {
        log::info("online: leaving room {}", client_->code());
        client_->leave();
        sound(audio::SoundId::RoomLeave);
    }
    endRoom();
    goTo(OnlinePage::Menu);
}

void OnlinePlay::close() {
    if (page_ == OnlinePage::Closed) return;
    if (client_ || link_) leaveRoom();
    arcade_.leaveOnline();
    page_ = OnlinePage::Closed;
    menu_ = {};
    banner_.reset();
    log::info("online: menu closed");
}

void OnlinePlay::roomClosed(net::CloseReason why) {
    log::info("online: the room closed ({})", closeMessage(why).empty() ? "left" : closeMessage(why));
    if (linkedSession_ && !matchDone_) log::info("online: the match ends unfinished; it does not count");
    arcade_.showOnlineMenu();
    endRoom();
    // A code that did not work: back to the code, to fix it.
    const bool retype = why == net::CloseReason::NoSuchRoom || why == net::CloseReason::RoomFull || why == net::CloseReason::MatchRunning;
    goTo(retype ? OnlinePage::Code : OnlinePage::Menu);
    if (retype) keyCursor_ = static_cast<int>(keys_.size()) - 1;
    const std::string_view msg = closeMessage(why);
    if (!msg.empty()) showBanner(std::string(msg), why != net::CloseReason::HostLeft);
    sound(why == net::CloseReason::HostLeft ? audio::SoundId::RoomLeave : audio::SoundId::MenuBack);
}

void OnlinePlay::castVote() {
    if (!client_ || client_->state() != net::ClientState::Lobby || modes_.empty()) return;
    client_->vote(static_cast<int>(modes_[static_cast<std::size_t>(voteIndex_)]));
    client_->setReady(true);
    sound(audio::SoundId::VoteCast);
    buildLobby();
}

void OnlinePlay::refreshModes() {
    modes_ = onlineModes(arcade_.enabledModes(), gameplay::kMaxStations);
    voteIndex_ = std::clamp(voteIndex_, 0, static_cast<int>(modes_.size()) - 1);
}

int OnlinePlay::localStation() const { return client_ && client_->localStation() ? *client_->localStation() : -1; }

std::optional<std::uint32_t> OnlinePlay::pingMs(int station) const { return client_ ? client_->pingMs(station) : std::nullopt; }

const std::string& OnlinePlay::roomCode() const {
    static const std::string kNone;
    return client_ ? client_->code() : kNone;
}

std::string_view OnlinePlay::seatName(int station) const {
    if (!client_ || station < 0 || station >= gameplay::kMaxStations) return {};
    return client_->roster().seats[static_cast<std::size_t>(station)].name;
}

std::string OnlinePlay::connectingText() const {
    if (!link_ || !link_->transport()) return "finding the online server";
    if (joining_) return (watchCode_ ? "watching " : "joining ") + joinCode_;
    return "opening a room";
}

// ---- the tick

void OnlinePlay::tick(std::uint64_t wallUs, int localPresses) {
    constexpr double dt = gameplay::geom::kTickSeconds;
    pageTime_ += dt;
    if (banner_ && (banner_->age += dt) > kBannerSeconds) banner_.reset();
    for (EmotePop& p : pops_) p.age += dt;
    std::erase_if(pops_, [](const EmotePop& p) { return p.age > kEmoteSeconds; });
    emoteCooldown_ = std::max(0.0, emoteCooldown_ - dt);
    if (!link_) return;
    nowUs_ = link_->pump(wallUs);
    if (link_->failed()) return roomClosed(net::CloseReason::RelayUnreachable);
    if (!client_) {
        if (pending_ == Pending::None || !link_->transport()) return;
        openClient();
    }
    client_->update(nowUs_);
    // A new start from the host replaces the session the cabinet shows: let go of it before anything
    // reads it (normally the match was over long before).
    if (linkedSession_ && client_->session() != linkedSession_) {
        if (!matchDone_) log::info("online: the host started again before this match ended here; it does not count");
        matchDone_ = true;
        linkedSession_ = nullptr;
        arcade_.showOnlineLobby();
        if (page_ != OnlinePage::Lobby) goTo(OnlinePage::Lobby);
    }
    for (const net::ClientEvent& e : client_->takeEvents()) {
        onEvent(e);
        if (!client_) return; // the room closed
    }
    if (client_->state() == net::ClientState::InMatch && client_->session() != linkedSession_) linkMatch();
    stepMatch(localPresses);
    // The host's results rows come alive once everyone has had time to see the end.
    if (page_ == OnlinePage::Results && hosting() && pageTime_ >= kResultsMinSeconds && pageTime_ - dt < kResultsMinSeconds) buildResults();
}

void OnlinePlay::onEvent(const net::ClientEvent& e) {
    using T = net::ClientEventType;
    switch (e.type) {
    case T::RoomReady:
        log::info("online: in room {} ({})", client_->code(), client_->isHost() ? "host" : "guest");
        if (client_->isHost()) link_->roomOpened(client_->code());
        refreshModes();
        lastRoster_ = client_->roster();
        arcade_.showOnlineLobby();
        goTo(OnlinePage::Lobby);
        sound(audio::SoundId::RoomJoin);
        break;
    case T::RosterChanged: {
        const net::Roster& now = client_->roster();
        const int me = localStation();
        for (int s = 0; s < gameplay::kMaxStations; ++s) {
            const auto i = static_cast<std::size_t>(s);
            const bool was = lastRoster_.seats[i].kind == net::SeatKind::Human, is = now.seats[i].kind == net::SeatKind::Human;
            if (s == me) continue;
            if (was && !is && page_ == OnlinePage::Lobby) {
                showBanner(std::format("{} left", lastRoster_.seats[i].name.empty() ? std::format("P{}", s + 1) : lastRoster_.seats[i].name));
                sound(audio::SoundId::RoomLeave);
            }
            if (!was && is && page_ == OnlinePage::Lobby) sound(audio::SoundId::RoomJoin);
        }
        if (now.watching() != lastRoster_.watching() && page_ == OnlinePage::Lobby && !watching()) {
            showBanner(now.watching() > lastRoster_.watching() ? "someone is watching" : "a watcher left");
            sound(now.watching() > lastRoster_.watching() ? audio::SoundId::RoomJoin : audio::SoundId::RoomLeave);
        }
        lastRoster_ = now;
        if (page_ == OnlinePage::Lobby) buildLobby();
        break;
    }
    case T::StartReceived:
        if (const auto& setup = client_->pendingStart()) matchMode_ = setup->mode;
        if (!client_->acceptStart(cache_)) log::warn("online: the host's match could not be set up");
        break;
    case T::MatchStarted: linkMatch(); break;
    case T::EmoteReceived: {
        std::erase_if(pops_, [&](const EmotePop& p) { return p.station == e.station; });
        pops_.push_back({e.station, e.emote, 0.0});
        sound(audio::SoundId::Emote);
        break;
    }
    case T::StationDropped:
        showBanner(std::format("P{} left", e.station + 1));
        sound(audio::SoundId::RoomLeave);
        break;
    case T::Desynced:
        if (linkedSession_ && !matchDone_) {
            log::warn("online: out of sync with the host; this match does not count");
            finishMatch(false);
            showBanner("out of sync - this match doesn't count", true);
        }
        break;
    case T::BackInLobby:
        if (client_->state() == net::ClientState::InMatch) break; // the host's rematch is already under way
        if (linkedSession_ && !matchDone_) finishMatch(linkedSession_->confirmedOver());
        linkedSession_ = nullptr;
        arcade_.showOnlineLobby();
        lastRoster_ = client_->roster();
        goTo(OnlinePage::Lobby);
        break;
    case T::Closed: roomClosed(client_->closeReason()); break;
    }
}

void OnlinePlay::linkMatch() {
    net::RollbackSession* s = client_ ? client_->session() : nullptr;
    if (!s || s == linkedSession_) return;
    linkedSession_ = s;
    matchDone_ = false;
    matchCounted_ = false;
    const int me = localStation();
    const gameplay::Match& m = s->match();
    // The line-up from the match itself (the host's setup, as every device parsed it).
    players::Lineup lineup;
    lineup.mode = players::GameMode::Multiplayer;
    for (int st = 0; st < gameplay::kMaxStations; ++st) {
        const auto i = static_cast<std::size_t>(st);
        bots_[i].reset();
        const auto& p = m.participant(st);
        if (!p) continue;
        if (p->kind == gameplay::ParticipantKind::Bot) {
            lineup.seats[i] = players::SeatKind::Bot;
            ++lineup.bots;
            // The host plays its CPU seats: their presses are its input for those stations.
            if (s->isLocal(st) && botFactory_) {
                const std::uint8_t level = client_->roster().seats[i].level;
                bots_[i] = botFactory_(cpuDifficulty(level), (static_cast<std::uint64_t>(rng_.next()) << 8) | static_cast<std::uint64_t>(st));
            }
        } else if (st == me) {
            lineup.seats[i] = players::SeatKind::Human;
            ++lineup.humans;
        } else {
            lineup.seats[i] = players::SeatKind::Remote;
        }
    }
    arcade_.beginLinkedMatch(m, matchMode_, lineup);
    emoteChoice_ = 0;
    goTo(OnlinePage::Match);
    if (me >= 0)
        log::info("online: {} match in room {}: station P{} is this device", gameplay::modeKey(matchMode_), client_->code(), me + 1);
    else
        log::info("online: watching a {} match in room {}", gameplay::modeKey(matchMode_), client_->code());
}

void OnlinePlay::stepMatch(int localPresses) {
    if (!client_ || client_->state() != net::ClientState::InMatch || !linkedSession_ || client_->session() != linkedSession_) return;
    net::RollbackSession& s = *client_->session();
    const gameplay::Match& m = s.match();
    std::array<int, gameplay::kMaxStations> presses{};
    const int me = localStation();
    if (!matchDone_ && me >= 0) presses[static_cast<std::size_t>(me)] = std::max(0, localPresses);
    if (!matchDone_ && s.canAdvance() && m.phase() == gameplay::MatchPhase::Playing && !m.paused())
        for (int st = 0; st < gameplay::kMaxStations; ++st) {
            const auto i = static_cast<std::size_t>(st);
            if (bots_[i] && m.stationInRound(st))
                presses[i] += bots_[i]->think(m.rotor().state(), m.field(st), m.roundTime(), m.roundTimeLeft(), m.tickCount() + 1);
        }
    const net::StepResult r = client_->stepMatch(presses);
    std::vector<gameplay::MatchEvent> shown;
    for (const net::TimedEvent& te : s.takePresentationEvents()) {
        if (te.event.type == gameplay::MatchEventType::RoundStarted)
            for (auto& b : bots_)
                if (b) b->beginRound(m.mutator() == gameplay::Mutator::Blind);
        shown.push_back(te.event);
    }
    s.takeConfirmedEvents(); // progress counts the final state, at the end
    // A watcher catching up on a match under way plays it fast and quietly.
    if (!matchDone_ && !client_->catchingUp()) arcade_.linkedEvents(shown);
    if (r == net::StepResult::Over && !matchDone_) finishMatch(true);
    if (r == net::StepResult::Desynced && !matchDone_) {
        finishMatch(false);
        showBanner("out of sync - this match doesn't count", true);
    }
}

void OnlinePlay::finishMatch(bool completed) {
    if (matchDone_ || !linkedSession_) return;
    matchDone_ = true;
    matchCounted_ = completed;
    if (completed) {
        lastHash_ = gameplay::stateHash(linkedSession_->match());
        ++matchesFinished_;
    }
    log::info("online: match over ({}), state {:016x}", completed ? "every device's input in" : "not counted",
              gameplay::stateHash(linkedSession_->match()));
    arcade_.finishLinkedMatch(completed);
    goTo(OnlinePage::Results);
}

void OnlinePlay::hostStart() {
    if (!hosting() || client_->state() != net::ClientState::Lobby) return;
    const net::Roster& r = client_->roster();
    if (r.occupied() < 2) {
        showBanner("waiting for a second player");
        sound(audio::SoundId::MenuBack);
        return;
    }
    const auto allowed = onlineModes(arcade_.enabledModes(), r.occupied());
    net::MatchSpec spec;
    specFor(spec, r, allowed);
    matchMode_ = spec.mode;
    if (!client_->startMatch(spec, cache_)) {
        sound(audio::SoundId::MenuBack);
        return;
    }
    lastSpec_ = spec;
    log::info("online: starting {} for {} player(s)", gameplay::modeKey(spec.mode), r.occupied());
    linkMatch();
}

void OnlinePlay::setPresets(std::vector<MatchPreset> presets) {
    const std::string kept = roomPreset() ? roomPreset()->name : std::string();
    presets_ = std::move(presets);
    roomPreset_.reset();
    for (std::size_t i = 0; i < presets_.size() && !kept.empty(); ++i)
        if (presets_[i].name == kept) roomPreset_ = i;
    if (page_ == OnlinePage::Lobby) buildLobby();
}

const MatchPreset* OnlinePlay::roomPreset() const {
    return roomPreset_ && *roomPreset_ < presets_.size() ? &presets_[*roomPreset_] : nullptr;
}

void OnlinePlay::specFor(net::MatchSpec& spec, const net::Roster& r, const std::vector<gameplay::ModeId>& allowed) {
    lastPreset_.reset();
    if (const MatchPreset* p = roomPreset()) {
        // A preset plays its own mode, even one the operator left out of the vote.
        if (onlineModes({p->mode}, r.occupied()).front() == p->mode) {
            spec.mode = p->mode;
            spec.config = arcade_.configFor(spec.mode);
            applyPreset(*p, spec.config);
            lastPreset_ = *p;
            log::info("online: the room plays the preset '{}'", p->name);
            return;
        }
        showBanner(std::format("'{}' needs other players - the vote decides", p->name));
    }
    spec.mode = pickOnlineMode(r, allowed, rng_);
    spec.config = arcade_.configFor(spec.mode);
}

void OnlinePlay::rematch() {
    if (!hosting() || client_->state() != net::ClientState::InMatch || pageTime_ < kResultsMinSeconds) {
        sound(audio::SoundId::MenuBack);
        return;
    }
    client_->returnToLobby();
    const net::Roster& r = client_->roster();
    const auto allowed = onlineModes(arcade_.enabledModes(), r.occupied());
    net::MatchSpec spec = lastSpec_;
    if (std::find(allowed.begin(), allowed.end(), spec.mode) == allowed.end()) {
        spec.mode = pickOnlineMode(r, allowed, rng_);
        lastPreset_.reset();
    }
    spec.config = arcade_.configFor(spec.mode);
    if (lastPreset_ && lastPreset_->mode == spec.mode) applyPreset(*lastPreset_, spec.config); // the same custom rules again
    matchMode_ = spec.mode;
    if (r.occupied() < 2 || !client_->startMatch(spec, cache_)) {
        showBanner("everyone else left");
        arcade_.showOnlineLobby();
        linkedSession_ = nullptr;
        goTo(OnlinePage::Lobby);
        return;
    }
    lastSpec_ = spec;
    log::info("online: rematch, {}", gameplay::modeKey(spec.mode));
    linkMatch();
}

void OnlinePlay::backToRoom() {
    if (!hosting() || pageTime_ < kResultsMinSeconds) {
        sound(audio::SoundId::MenuBack);
        return;
    }
    if (client_->state() == net::ClientState::InMatch) client_->returnToLobby();
    arcade_.showOnlineLobby();
    linkedSession_ = nullptr;
    lastRoster_ = client_->roster();
    goTo(OnlinePage::Lobby);
}

// ---- emotes

void OnlinePlay::moveEmote(int dir) {
    emoteChoice_ = ((emoteChoice_ + dir) % net::kEmoteCount + net::kEmoteCount) % net::kEmoteCount;
    sound(audio::SoundId::MenuMove);
    if (page_ == OnlinePage::Lobby) buildLobby();
}

bool OnlinePlay::emoteReady() const {
    if (!client_ || emoteCooldown_ > 0.0 || client_->watching()) return false; // watchers keep quiet
    const net::ClientState st = client_->state();
    return st == net::ClientState::Lobby || st == net::ClientState::InMatch;
}

bool OnlinePlay::sendEmote(net::Emote e) {
    if (!emoteReady()) return false;
    client_->emote(e);
    emoteCooldown_ = kEmoteCooldown;
    phoneEmotes_ = false;
    for (std::size_t i = 0; i < kEmoteOrder.size(); ++i)
        if (kEmoteOrder[i] == e) emoteChoice_ = static_cast<int>(i);
    return true;
}

bool OnlinePlay::emotesBetweenRounds() const {
    if (page_ != OnlinePage::Match || !linkedSession_ || matchDone_ || watching()) return false;
    return linkedSession_->match().phase() != gameplay::MatchPhase::Playing;
}

void OnlinePlay::togglePhoneEmotes() {
    phoneEmotes_ = !phoneEmotes_;
    sound(audio::SoundId::MenuMove);
}

// ---- odds and ends

void OnlinePlay::showBanner(std::string text, bool bad) { banner_ = Banner{std::move(text), 0.0, bad}; }

void OnlinePlay::sound(audio::SoundId id) { events_.push_back({OnlineEventType::Sound, id, {}}); }

std::vector<OnlineEvent> OnlinePlay::takeEvents() { return std::exchange(events_, {}); }

} // namespace spindle::arcade
