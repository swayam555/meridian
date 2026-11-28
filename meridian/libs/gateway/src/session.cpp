#include "meridian/gateway/session.hpp"

#include <algorithm>

namespace meridian::gateway {

Session::Session(OwnerId owner, SessionConfig cfg, const core::Clock& clock, Role role)
    : cfg_(cfg), clock_(&clock), role_(role), owner_(owner), last_in_(clock.now()), last_out_(clock.now()) {}

void Session::set_cl_id_store(std::unordered_set<ClientOrderId>* store) { ids_ = store ? store : &own_ids_; }

void Session::queue_outbound(MsgType type, std::span<const std::byte> payload) {
    if (dead_) return;
    std::vector<std::byte> frame;
    if (cfg_.resend_buffer > 0 && sent_.size() >= cfg_.resend_buffer) {  // recycle the oldest allocation
        frame = std::move(sent_.front());
        sent_.pop_front();
        frame.clear();
    }
    if (encode_frame(type, kProtocolVersion, next_out_, payload, frame) == 0) return;
    ++next_out_;
    ++frames_sent_;
    last_out_ = clock_->now();
    out_.insert(out_.end(), frame.begin(), frame.end());
    if (cfg_.resend_buffer > 0) sent_.push_back(std::move(frame));
    if (out_.size() > cfg_.max_out_bytes) dead_ = true;
}

Session::Action Session::session_reject(SessionRejectReason reason, Seq ref) {
    queue_outbound(MsgType::SessionReject, encode(SessionRejectMsg{reason, ref}).view());
    return dead_ ? Action::Disconnect : Action::Reject;
}

Session::Action Session::drop(SessionRejectReason reason, Seq ref) {
    session_reject(reason, ref);
    dead_ = true;
    return Action::Disconnect;
}

void Session::accept_logon() {
    queue_outbound(MsgType::LogonAck, encode(LogonAckMsg{owner_, expected_}).view());
}

void Session::refuse(SessionRejectReason reason, Seq ref) { drop(reason, ref); }

bool Session::poll_timers() {
    if (dead_) return true;
    const Ts now = clock_->now();
    if (now - last_in_ >= cfg_.timeout_ns) {
        dead_ = true;
        return true;
    }
    if (logged_on_ && now - last_out_ >= cfg_.heartbeat_ns) queue_outbound(MsgType::Heartbeat, {});
    return dead_;
}

Session::Action Session::on_inbound(const FrameHeader& h, std::span<const std::byte> payload) {
    if (dead_) return Action::Disconnect;
    last_in_ = clock_->now();
    if (h.version != kProtocolVersion) return drop(SessionRejectReason::BadVersion, h.seq);
    if (h.seq == 0) return drop(SessionRejectReason::BadFrame, h.seq);

    // Before logon a server takes only Hello and Logon, strictly in order.
    if (role_ == Role::Server && !logged_on_) {
        if (h.seq < expected_) return Action::Duplicate;
        if (h.seq != expected_ || (h.type != MsgType::Hello && h.type != MsgType::Logon))
            return drop(SessionRejectReason::NotLoggedOn, h.seq);
        ++expected_;
        return process(h, payload);
    }
    if (h.type == MsgType::SequenceReset) return sequence_reset(h, payload);
    if (h.seq < expected_) return Action::Duplicate;
    if (h.seq > expected_) {
        if (held_.contains(h.seq)) return Action::Duplicate;
        if (held_.size() >= cfg_.gap_buffer || payload.size() > kMaxPayload)
            return drop(SessionRejectReason::GapOverflow, h.seq);
        bool done = false;
        if (h.type == MsgType::ResendRequest) {  // act now, or two gapped peers would wait for each other
            if (resend(h, payload) == Action::Disconnect) return Action::Disconnect;
            done = true;
        }
        held_.emplace(h.seq, Held{h, {payload.begin(), payload.end()}, done});
        if (gap_high_ == 0) queue_outbound(MsgType::ResendRequest, encode(ResendRequestMsg{expected_, 0}).view());
        gap_high_ = std::max(gap_high_, h.seq);
        return dead_ ? Action::Disconnect : Action::GapDetected;
    }
    ++expected_;
    return process(h, payload);
}

bool Session::next_buffered(FrameHeader& h, std::vector<std::byte>& payload, Action& action) {
    if (dead_) return false;
    while (!held_.empty() && held_.begin()->first < expected_) held_.erase(held_.begin());
    if (gap_high_ != 0 && expected_ > gap_high_) gap_high_ = 0;
    if (held_.empty() || held_.begin()->first != expected_) return false;
    Held x = std::move(held_.begin()->second);
    held_.erase(held_.begin());
    ++expected_;
    h = x.h;
    payload = std::move(x.payload);
    action = x.done ? Action::None : process(h, payload);
    return true;
}

Session::Action Session::sequence_reset(const FrameHeader& h, std::span<const std::byte> payload) {
    SequenceResetMsg m;
    const bool in_order = h.seq == expected_;
    if (!decode(payload, m)) {
        if (in_order) ++expected_;
        return session_reject(SessionRejectReason::BadPayload, h.seq);
    }
    // new_seq is the next seq to expect; it only moves forward.
    expected_ = std::max(m.new_seq, in_order ? expected_ + 1 : expected_);
    return Action::None;
}

Session::Action Session::resend(const FrameHeader& h, std::span<const std::byte> payload) {
    ResendRequestMsg m;
    if (!decode(payload, m) || m.from == 0 || (m.to != 0 && m.to < m.from))
        return session_reject(SessionRejectReason::BadPayload, h.seq);
    const Seq last = next_out_ - 1;
    const Seq to = m.to == 0 ? last : std::min(m.to, last);
    if (m.from > to) return Action::None;
    const Seq first_kept = next_out_ - static_cast<Seq>(sent_.size());
    if (m.from < first_kept) return drop(SessionRejectReason::ResendUnavailable, h.seq);
    for (Seq s = m.from; s <= to; ++s) {
        const std::vector<std::byte>& f = sent_[static_cast<std::size_t>(s - first_kept)];
        if (out_.size() + f.size() > cfg_.max_out_bytes) {
            dead_ = true;
            return Action::Disconnect;
        }
        out_.insert(out_.end(), f.begin(), f.end());
        ++frames_sent_;
    }
    last_out_ = clock_->now();
    return Action::None;
}

Session::Action Session::process(const FrameHeader& h, std::span<const std::byte> payload) {
    const bool pre_logon = role_ == Role::Server && !logged_on_;
    if (!known_type(h.type)) return session_reject(SessionRejectReason::UnknownType, h.seq);
    if (!payload_size_ok(h.type, payload.size()))
        return pre_logon ? drop(SessionRejectReason::BadPayload, h.seq)
                         : session_reject(SessionRejectReason::BadPayload, h.seq);
    if (h.type == MsgType::Heartbeat) return Action::None;
    if (h.type == MsgType::ResendRequest) return resend(h, payload);
    if (h.type == MsgType::SequenceReset) return Action::None;  // only reached for a held frame
    return role_ == Role::Server ? server_message(h, payload) : client_message(h, payload);
}

Session::Action Session::server_message(const FrameHeader& h, std::span<const std::byte> payload) {
    switch (h.type) {
        case MsgType::Hello: {
            HelloMsg m;
            if (hello_) return session_reject(SessionRejectReason::UnexpectedType, h.seq);
            if (!decode(payload, m) || m.protocol != kProtocolVersion) return drop(SessionRejectReason::BadVersion, h.seq);
            hello_ = true;
            queue_outbound(MsgType::HelloAck, encode(HelloAckMsg{cfg_.heartbeat_ns, cfg_.timeout_ns}).view());
            return Action::None;
        }
        case MsgType::Logon: {
            LogonMsg m;
            if (logged_on_) return session_reject(SessionRejectReason::UnexpectedType, h.seq);
            if (!hello_ || !decode(payload, m) || m.owner == 0 || (owner_ != 0 && m.owner != owner_))
                return drop(SessionRejectReason::BadLogon, h.seq);
            owner_ = m.owner;
            user_.assign(m.user.begin(), std::find(m.user.begin(), m.user.end(), '\0'));
            logged_on_ = true;
            return Action::Deliver;
        }
        case MsgType::Logout: return Action::Deliver;
        case MsgType::NewOrder: {
            NewOrderMsg m;
            if (!decode(payload, m)) return session_reject(SessionRejectReason::BadPayload, h.seq);
            if (!ids_->insert(m.cl_id).second) {
                queue_outbound(MsgType::Reject,
                               encode(RejectMsg{m.cl_id, 0, MsgType::NewOrder, kRejectDuplicateClId}).view());
                return dead_ ? Action::Disconnect : Action::Reject;
            }
            return Action::Deliver;
        }
        case MsgType::Cancel: {
            CancelMsg m;
            return decode(payload, m) ? Action::Deliver : session_reject(SessionRejectReason::BadPayload, h.seq);
        }
        case MsgType::Modify: {
            ModifyMsg m;
            return decode(payload, m) ? Action::Deliver : session_reject(SessionRejectReason::BadPayload, h.seq);
        }
        default: return session_reject(SessionRejectReason::UnexpectedType, h.seq);
    }
}

Session::Action Session::client_message(const FrameHeader& h, std::span<const std::byte>) {
    switch (h.type) {
        case MsgType::LogonAck: logged_on_ = true; return Action::Deliver;
        case MsgType::HelloAck:
        case MsgType::Logout:
        case MsgType::Ack:
        case MsgType::Reject:
        case MsgType::Fill:
        case MsgType::CancelAck:
        case MsgType::ReplaceAck:
        case MsgType::MarketData:
        case MsgType::SessionReject: return Action::Deliver;
        default: return session_reject(SessionRejectReason::UnexpectedType, h.seq);
    }
}

}  // namespace meridian::gateway
