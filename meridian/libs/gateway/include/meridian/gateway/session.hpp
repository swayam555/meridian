// Session layer: a pure state machine with an injected clock and no sockets. One instance per connection; sequence
// numbers start at 1 in each direction and are not resumed across connections.
//
// Inbound: seq == expected is processed; lower is a Duplicate; higher is a gap (a ResendRequest is queued once, the
// frame is held, up to gap_buffer frames). ResendRequest and SequenceReset act even when they arrive ahead of a gap.
// After a call returns, drain next_buffered() to receive held frames that became in-order.
// Outbound: every queued message gets the next seq and is kept (resend_buffer of them) for retransmission.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include "meridian/core/clock.hpp"
#include "meridian/gateway/frame.hpp"
#include "meridian/gateway/messages.hpp"

namespace meridian::gateway {

struct SessionConfig {
    Ts heartbeat_ns = 1'000'000'000;
    Ts timeout_ns = 3'000'000'000;
    std::size_t resend_buffer = 1 << 16;  // messages kept for retransmission
    std::size_t gap_buffer = 1024;        // out-of-order inbound frames held
    std::size_t max_out_bytes = 16u << 20;  // unsent bytes before a slow peer is dropped
};

class Session {
  public:
    enum class Role { Server, Client };
    // Deliver: the caller must act on the message (server: Logon, Logout, NewOrder, Cancel, Modify; client: replies
    // and market data). Reject: the session already queued the Reject / SessionReject and stays up.
    // Disconnect: drop the connection after flushing out_bytes().
    enum class Action { None, Deliver, Duplicate, GapDetected, Reject, Disconnect };

    // owner = 0 on a server means "take the owner from the Logon"; otherwise the Logon must match it.
    Session(OwnerId owner, SessionConfig cfg, const core::Clock& clock, Role role = Role::Server);

    Action on_inbound(const FrameHeader&, std::span<const std::byte> payload);
    // Next held frame that is now in order; false if there is none.
    bool next_buffered(FrameHeader&, std::vector<std::byte>& payload, Action&);
    void queue_outbound(MsgType, std::span<const std::byte> payload);
    // Queues a Heartbeat when due. Returns true if the peer timed out (or the session is already dead).
    bool poll_timers();

    // Server side, after on_inbound delivered a Logon: accept (queues LogonAck) or refuse (SessionReject + dead).
    void accept_logon();
    void refuse(SessionRejectReason, Seq ref_seq);

    bool seen_cl_id(ClientOrderId id) const { return ids_->contains(id); }
    // Lets a server keep one cl_id set per owner across reconnects. The set must outlive the session.
    void set_cl_id_store(std::unordered_set<ClientOrderId>* store);

    std::vector<std::byte>& out_bytes() { return out_; }  // the caller removes what it has sent
    bool logged_on() const { return logged_on_; }
    bool dead() const { return dead_; }
    OwnerId owner() const { return owner_; }
    const std::string& user() const { return user_; }
    Seq next_in_seq() const { return expected_; }
    Seq next_out_seq() const { return next_out_; }
    std::uint64_t frames_sent() const { return frames_sent_; }  // retransmissions included

  private:
    struct Held {
        FrameHeader h;
        std::vector<std::byte> payload;
        bool done;  // already acted on (ResendRequest)
    };
    Action process(const FrameHeader&, std::span<const std::byte>);
    Action server_message(const FrameHeader&, std::span<const std::byte>);
    Action client_message(const FrameHeader&, std::span<const std::byte>);
    Action resend(const FrameHeader&, std::span<const std::byte>);
    Action sequence_reset(const FrameHeader&, std::span<const std::byte>);
    Action session_reject(SessionRejectReason, Seq ref);  // returns Reject
    Action drop(SessionRejectReason, Seq ref);            // returns Disconnect

    SessionConfig cfg_;
    const core::Clock* clock_;
    Role role_;
    OwnerId owner_;
    std::string user_;
    bool hello_ = false, logged_on_ = false, dead_ = false;
    Seq expected_ = 1, next_out_ = 1;
    Seq gap_high_ = 0;  // highest seq seen while a gap is open, 0 = no ResendRequest outstanding
    Ts last_in_, last_out_;
    std::uint64_t frames_sent_ = 0;
    std::map<Seq, Held> held_;
    std::deque<std::vector<std::byte>> sent_;  // encoded frames; the last one has seq next_out_ - 1
    std::vector<std::byte> out_;
    std::unordered_set<ClientOrderId> own_ids_;  // lookup only, never iterated
    std::unordered_set<ClientOrderId>* ids_ = &own_ids_;
};

}  // namespace meridian::gateway
