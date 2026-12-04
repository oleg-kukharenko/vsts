#include "tcp_server.hpp"

#include <cstdio>
#include <cstring>
#include <cerrno>
#include <algorithm>

#include <sys/socket.h>
#include <sys/types.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>

TcpServer::~TcpServer() {
    stop();
}

bool TcpServer::start(uint16_t port, const char* bind_addr) {
    listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        std::fprintf(stderr, "[TCP] socket() failed: %s\n", strerror(errno));
        return false;
    }

    int opt = 1;
    setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    inet_aton(bind_addr, &addr.sin_addr);

    if (bind(listen_fd_, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::fprintf(stderr, "[TCP] bind(%s:%u) failed: %s\n", bind_addr, port, strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    if (listen(listen_fd_, 8) < 0) {
        std::fprintf(stderr, "[TCP] listen() failed: %s\n", strerror(errno));
        ::close(listen_fd_);
        listen_fd_ = -1;
        return false;
    }

    int flags = fcntl(listen_fd_, F_GETFL, 0);
    fcntl(listen_fd_, F_SETFL, flags | O_NONBLOCK);

    running_.store(true);
    accept_thread_ = std::thread(&TcpServer::accept_loop, this);

    std::printf("[TCP] Listening on %s:%u\n", bind_addr, port);
    return true;
}

void TcpServer::set_welcome(const void* data, size_t len) {
    std::lock_guard<std::mutex> lock(welcome_mu_);
    welcome_msg_.assign(static_cast<const uint8_t*>(data),
                        static_cast<const uint8_t*>(data) + len);
}

void TcpServer::accept_loop() {
    while (running_.load()) {
        struct pollfd pfd{};
        pfd.fd = listen_fd_;
        pfd.events = POLLIN;

        int ret = poll(&pfd, 1, 200);
        if (ret <= 0) continue;

        struct sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);
        int cfd = accept(listen_fd_, (struct sockaddr*)&client_addr, &addr_len);
        if (cfd < 0) continue;

        int nopt = 1;
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &nopt, sizeof(nopt));

        int sndbuf = 1300000;
        setsockopt(cfd, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));

        char addr_str[64];
        inet_ntop(AF_INET, &client_addr.sin_addr, addr_str, sizeof(addr_str));

        // Send welcome message (CONFIG) to new client
        {
            std::lock_guard<std::mutex> wlock(welcome_mu_);
            if (!welcome_msg_.empty()) {
                size_t sent = 0;
                while (sent < welcome_msg_.size()) {
                    ssize_t n = send(cfd, welcome_msg_.data() + sent,
                                     welcome_msg_.size() - sent, MSG_NOSIGNAL);
                    if (n <= 0) break;
                    sent += (size_t)n;
                }
                if (sent < welcome_msg_.size()) {
                    std::fprintf(stderr, "[TCP] Failed to send config to %s:%u\n",
                                 addr_str, ntohs(client_addr.sin_port));
                    ::close(cfd);
                    continue;
                }
            }
        }

        {
            std::lock_guard<std::mutex> lock(clients_mu_);
            clients_.push_back(cfd);
        }

        std::printf("[TCP] Client connected: %s:%u (fd=%d, total=%d)\n",
                    addr_str, ntohs(client_addr.sin_port), cfd, client_count());
    }
}

void TcpServer::broadcast(const void* data, size_t len) {
    std::lock_guard<std::mutex> lock(clients_mu_);
    if (clients_.empty()) return;

    std::vector<int> dead;

    for (int fd : clients_) {
        size_t sent = 0;
        const auto* ptr = static_cast<const uint8_t*>(data);

        while (sent < len) {
            ssize_t n = send(fd, ptr + sent, len - sent, MSG_NOSIGNAL);
            if (n < 0) {
                if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                dead.push_back(fd);
                break;
            }
            sent += (size_t)n;
        }
    }

    for (int fd : dead) {
        std::printf("[TCP] Client disconnected (fd=%d)\n", fd);
        ::close(fd);
        clients_.erase(std::remove(clients_.begin(), clients_.end(), fd), clients_.end());
    }
}

void TcpServer::stop() {
    running_.store(false);
    if (accept_thread_.joinable()) accept_thread_.join();

    std::lock_guard<std::mutex> lock(clients_mu_);
    for (int fd : clients_) ::close(fd);
    clients_.clear();

    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }
}

int TcpServer::client_count() const {
    std::lock_guard<std::mutex> lock(clients_mu_);
    return (int)clients_.size();
}
