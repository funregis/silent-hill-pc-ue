// SPDX-License-Identifier: GPL-3.0-or-later
//
// The session and the room key of a build without the multiplayer transport (cmake/coop_net.cmake): no session starts,
// and the Multiplayer menu says why (transport_available()).
#include "net/crypto/room_key.h"
#include "net/session/net_session.h"

namespace sh::net {

std::string route_text(const std::string&, bool) { return {}; }
std::string parse_route_text(const std::string&, bool& resume) {
    resume = false;
    return {};
}
std::string new_route_token() { return {}; }
std::string route_bye_text() { return {}; }
bool is_route_bye(const std::string&) { return false; }
std::string canonical_fingerprint(const std::string& text) { return text; }

std::unique_ptr<RouteSource> direct_route_source(std::uint16_t, std::uint16_t*, const std::string&) { return nullptr; }
std::shared_ptr<SignalRoute> direct_route(const std::string&, std::uint16_t) { return nullptr; }

struct NetSession::Impl {};

NetSession::NetSession() = default;
NetSession::~NetSession() = default;

Result<void> NetSession::host(std::unique_ptr<RouteSource>, const Digest&, const std::string&, const LocalInfo&,
                              const IceSettings&, NetemSettings) {
    return Result<void>::fail("this build has no multiplayer transport");
}
Result<void> NetSession::join(std::shared_ptr<SignalRoute>, const Digest&, const LocalInfo&, const IceSettings&,
                              NetemSettings) {
    return Result<void>::fail("this build has no multiplayer transport");
}

void NetSession::update(std::uint64_t, std::uint32_t) {}
std::vector<NetEvent> NetSession::take_events() { return {}; }
bool NetSession::send(int, const Body&, std::uint32_t) { return false; }
void NetSession::broadcast(const Body&, std::uint32_t, int) {}
void NetSession::send_own(const Body&, std::uint32_t) {}
void NetSession::send_own_to(std::uint16_t, const Body&, std::uint32_t) {}
void NetSession::relay(int, const Body&, std::uint32_t, std::uint16_t) {}
void NetSession::drop(int, LeaveReason) {}
void NetSession::close(LeaveReason) {}
bool NetSession::hosting() const { return false; }
bool NetSession::active() const { return false; }
int NetSession::local_index() const { return -1; }
std::vector<PeerInfo> NetSession::peers() const { return {}; }
void NetSession::break_link(int, bool) {}
void NetSession::break_route(int) {}
std::size_t NetSession::buffered(int) const { return 0; }
std::uint64_t NetSession::silent_ms(int) const { return ~std::uint64_t{0}; }
std::uint64_t NetSession::bytes_sent() const { return 0; }
std::uint64_t NetSession::bytes_received() const { return 0; }
std::uint64_t NetSession::relayed() const { return 0; }
std::uint64_t NetSession::relays_spared() const { return 0; }

namespace room {

std::string new_code() { return {}; }
std::optional<std::string> normalize_code(std::string_view) { return std::nullopt; }
std::optional<std::string> normalize_public_code(std::string_view) { return std::nullopt; }
std::string group_code(std::string_view canonical) { return std::string(canonical); }
Digest room_key(std::string_view, std::string_view) { return {}; }
Digest room_key(std::string_view, const Digest&, std::string_view) { return {}; }
std::optional<std::string> clean_password(std::string_view) { return std::nullopt; }
std::string new_password_salt() { return {}; }
std::string password_verifier(std::string_view, std::string_view) { return {}; }
Digest password_key(std::string_view, std::string_view) { return {}; }
std::string lookup_value(std::string_view) { return {}; }
Digest mac(const Digest&, std::string_view, std::span<const std::uint8_t>) { return {}; }
// Nothing here made a digest: none is right.
bool same(const Digest&, const Digest&) { return false; }
Digest sha256(std::span<const std::uint8_t>) { return {}; }
std::string hex(std::span<const std::uint8_t>) { return {}; }
void random_bytes(std::span<std::uint8_t>) {}
Sha256::Sha256() : ctx_(nullptr) {}
Sha256::~Sha256() = default;
void Sha256::update(std::span<const std::uint8_t>) {}
Digest Sha256::finish() { return {}; }

}  // namespace room

}  // namespace sh::net
