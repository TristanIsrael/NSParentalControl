/*
 * NS Parental Control
 * Copyright (C) 2025 Tristan Israël
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "net.h"
#include "../logger.h"

#include <switch.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

using namespace alefbet::pctrl::logger;

namespace {

    bool g_initialized = false;

    /*! @brief Returns the monotonic time in nanoseconds. */
    std::uint64_t nowNs() {
        return armTicksToNs(armGetSystemTick());
    }

    /*! @brief Parses a dotted IPv4 address.
     *
     * Only literal addresses are accepted: the resolver of the Switch is
     * provided by libnx but its headers are not part of the application SDK, and
     * the broker of a Home Assistant installation has a stable LAN address.
     */
    bool resolveIpv4(const std::string& host, struct in_addr& out) {
        unsigned a = 0, b = 0, c = 0, d = 0;
        char extra = 0;
        if(std::sscanf(host.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra) == 4 &&
           a <= 255 && b <= 255 && c <= 255 && d <= 255) {
            const std::uint32_t value = (a << 24) | (b << 16) | (c << 8) | d;
            out.s_addr = htonl(value);
            return true;
        }

        return false;
    }

    /*! @brief Waits for an event on a single descriptor. */
    int pollFd(int fd, short events, std::uint32_t timeoutMs) {
        struct pollfd pfd = {};
        pfd.fd = fd;
        pfd.events = events;
        pfd.revents = 0;
        return ::poll(&pfd, 1, static_cast<int>(timeoutMs));
    }

}

namespace alefbet::pctrl::bridge::net {

    /*! @brief Initializes the socket driver with small buffers.
     *
     * The default configuration reserves more than 2 MB of transfer memory,
     * which is far too much for the sysmodule heap. Only one TCP connection is
     * used, so 4 KB buffers are enough.
     */
    bool ensureInitialized() {
        if(g_initialized) {
            return true;
        }

        SocketInitConfig config = {
            .tcp_tx_buf_size = 0x2000,
            .tcp_rx_buf_size = 0x2000,
            .tcp_tx_buf_max_size = 0x4000,
            .tcp_rx_buf_max_size = 0x4000,
            .udp_tx_buf_size = 0x800,
            .udp_rx_buf_size = 0x2000,
            .sb_efficiency = 2,
            .num_bsd_sessions = 1,
            .bsd_service_type = BsdServiceType_User,
        };

        const ::Result rc = socketInitialize(&config);
        if(R_FAILED(rc)) {
            logError("[Bridge] Could not initialize the socket driver: %i:%i\n", R_MODULE(rc), R_DESCRIPTION(rc));
            return false;
        }

        logInfo("[Bridge] Socket driver initialized\n");
        g_initialized = true;
        return true;
    }

    /*! @brief Releases the socket driver. */
    void shutdown() {
        if(!g_initialized) {
            return;
        }

        socketExit();
        g_initialized = false;
    }

    TcpClient::~TcpClient() {
        close();
    }

    /*! @brief Opens the TCP connection without blocking longer than the timeout.
     *
     * An unreachable broker must never block the bridge thread, so the socket is
     * switched to non-blocking mode for the connection attempt and polled.
     */
    bool TcpClient::connectTo(const std::string& host,
                              std::uint16_t port,
                              std::uint32_t timeoutMs,
                              bool logDetails) {
        close();

        struct in_addr address = {};
        if(!resolveIpv4(host, address)) {
            if(logDetails) {
                logError("[Bridge] Invalid broker address '%s' (an IPv4 address is required)\n", host.c_str());
            }
            return false;
        }

        const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if(fd < 0) {
            if(logDetails) {
                logError("[Bridge] Could not create the socket (%i)\n", errno);
            }
            return false;
        }

        struct sockaddr_in target = {};
        target.sin_family = AF_INET;
        target.sin_port = htons(port);
        target.sin_addr = address;

        ::fcntl(fd, F_SETFL, O_NONBLOCK);
        const int rc = ::connect(fd, reinterpret_cast<struct sockaddr*>(&target), sizeof(target));
        if(rc != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK && errno != EAGAIN) {
            if(logDetails) {
                logError("[Bridge] Could not connect to %s:%u (%i)\n", host.c_str(), static_cast<unsigned>(port), errno);
            }
            ::close(fd);
            return false;
        }

        if(rc != 0) {
            const int ready = pollFd(fd, POLLOUT, timeoutMs);
            if(ready <= 0) {
                if(logDetails) {
                    logError("[Bridge] Connection to %s:%u timed out\n", host.c_str(), static_cast<unsigned>(port));
                }
                ::close(fd);
                return false;
            }

            int error = 0;
            socklen_t length = sizeof(error);
            if(::getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) != 0) {
                if(logDetails) {
                    logError("[Bridge] Could not read the connection result (%i)\n", errno);
                }
                ::close(fd);
                return false;
            }
            if(error != 0) {
                if(logDetails) {
                    logError("[Bridge] Connection to %s:%u failed (%i)\n", host.c_str(), static_cast<unsigned>(port), error);
                }
                ::close(fd);
                return false;
            }
        }

        // The socket stays non-blocking for its whole lifetime: both the read
        // and the write paths are bounded by a poll() and a deadline.

        fd_ = fd;
        if(logDetails) {
            logInfo("[Bridge] Connected to %s:%u\n", host.c_str(), static_cast<unsigned>(port));
        }
        return true;
    }

    /*! @brief Sends the whole buffer, waiting for the socket to be writable if needed. */
    bool TcpClient::sendAll(const char* data, std::size_t size) {
        if(fd_ < 0) {
            return false;
        }

        std::size_t sent = 0;
        const std::uint64_t deadline = nowNs() + 5'000'000'000ULL;

        while(sent < size) {
            if(nowNs() >= deadline) {
                logError("[Bridge] The socket is not writable\n");
                return false;
            }

            const ssize_t rc = ::send(fd_, data + sent, size - sent, 0);
            if(rc > 0) {
                sent += static_cast<std::size_t>(rc);
                continue;
            }

            if(rc == 0) {
                logError("[Bridge] The connection was closed while sending\n");
                return false;
            }

            if(errno == EAGAIN || errno == EWOULDBLOCK) {
                pollFd(fd_, POLLOUT, 100);
                continue;
            }

            logError("[Bridge] Could not send data (%i)\n", errno);
            return false;
        }

        return true;
    }

    /*! @brief Waits for data and reads up to `size` bytes. */
    int TcpClient::readSome(char* buffer, std::size_t size, std::uint32_t timeoutMs) {
        if(fd_ < 0) {
            return -1;
        }

        const int ready = pollFd(fd_, POLLIN, timeoutMs);
        if(ready == 0) {
            return 0;
        }
        if(ready < 0) {
            return -1;
        }

        const ssize_t rc = ::recv(fd_, buffer, size, 0);
        if(rc == 0) {
            return -1;
        }
        if(rc < 0) {
            // The socket is non-blocking: a spurious wake-up is a timeout
            return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
        }

        return static_cast<int>(rc);
    }

    /*! @brief Closes the connection and releases the descriptor. */
    void TcpClient::close() {
        if(fd_ < 0) {
            return;
        }

        ::shutdown(fd_, SHUT_RDWR);
        ::close(fd_);
        fd_ = -1;
    }

}
