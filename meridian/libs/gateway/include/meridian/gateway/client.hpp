// Blocking gateway client. Not thread safe. Heartbeats are sent from inside poll(), so an application must poll at
// least once per heartbeat interval or the server will drop it.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>

#include "meridian/gateway/session.hpp"

namespace meridian::gateway {

class Client {
  public:
    using OnMessage = std::function<void(MsgType, std::span<const std::byte>)>;

    Client(std::string host, std::uint16_t port, OwnerId owner, std::string user, SessionConfig = {});
    ~Client();  // close()
    Client(Client&&) noexcept;
    Client& operator=(Client&&) noexcept;

    bool connect_and_logon(std::chrono::milliseconds timeout);
    // The send calls return false if the connection is gone. `sym` for cancel / modify may be left out when the
    // order was sent by this client and its Ack has been polled.
    bool send_new(const NewOrderMsg&);
    bool send_cancel(ClientOrderId request_id, OrderId, std::optional<SymbolId> sym = {});
    bool send_modify(OrderId, Px, Qty, std::optional<SymbolId> sym = {});
    bool send_logout();  // the server answers Logout after every earlier reply, then closes
    // Waits up to `timeout` for input and delivers every available message. Returns the number delivered, or -1 once
    // the connection is closed and nothing is left.
    int poll(std::chrono::milliseconds timeout, const OnMessage& on_msg);
    bool connected() const;
    void close();  // sends Logout if still logged on, then closes without waiting

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace meridian::gateway
