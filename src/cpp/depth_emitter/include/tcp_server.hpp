#pragma once
// tcp_server.hpp — Non-blocking TCP server for depth frame broadcasting
// Accepts multiple clients, sends welcome (config) + broadcasts frames/IMU

#include <cstdint>
#include <cstddef>
#include <vector>
#include <mutex>
#include <atomic>
#include <thread>

class TcpServer {
public:
    ~TcpServer();

    bool start(uint16_t port, const char* bind_addr = "0.0.0.0");

    // Set welcome message sent to each new client on connect (config msg)
    void set_welcome(const void* data, size_t len);

    // Broadcast data to all connected clients
    void broadcast(const void* data, size_t len);

    void stop();
    int client_count() const;

private:
    int listen_fd_ = -1;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;

    mutable std::mutex clients_mu_;
    std::vector<int> clients_;

    std::mutex welcome_mu_;
    std::vector<uint8_t> welcome_msg_;

    void accept_loop();
};
