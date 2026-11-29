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

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace alefbet::pctrl::bridge::net {

    /*! @brief Initializes the Switch socket driver once.
     *
     * The initialization uses small transfer buffers so that the sysmodule
     * keeps a low memory footprint (the socket driver allocates its transfer
     * memory on the heap). It is safe to call this function several times.
     *
     * @return true if the socket driver is ready.
     */
    bool ensureInitialized();

    /*! @brief Releases the socket driver (called when the sysmodule exits). */
    void shutdown();

    /*! @brief Minimal TCP client used by the MQTT connection.
     *
     * The connection attempt is non-blocking, so an unreachable broker cannot
     * block the bridge thread for more than the requested timeout.
     */
    class TcpClient {
    public:
        TcpClient() = default;
        ~TcpClient();
        TcpClient(const TcpClient&) = delete;
        TcpClient& operator=(const TcpClient&) = delete;

        /*! @brief Opens a connection to an IPv4 address.
         *
         * @param host Dotted IPv4 address.
         * @param port TCP port.
         * @param timeoutMs Maximum time to wait for the connection.
         * @param logDetails false to suppress the per-attempt error and success
         *        messages (the caller reports a throttled summary instead).
         */
        bool connectTo(const std::string& host,
                       std::uint16_t port,
                       std::uint32_t timeoutMs,
                       bool logDetails = true);

        /*! @brief Sends the whole buffer. @return true if all the bytes were sent. */
        bool sendAll(const char* data, std::size_t size);

        /*! @brief Waits for data and reads up to `size` bytes.
         *
         * @param buffer Destination buffer.
         * @param size Maximum number of bytes to read.
         * @param timeoutMs Maximum time to wait for data.
         * @return The number of bytes read, 0 on timeout, -1 if the connection is closed or broken.
         */
        int readSome(char* buffer, std::size_t size, std::uint32_t timeoutMs);

        /*! @brief Closes the connection. */
        void close();

        /*! @brief Whether the socket is open. */
        bool isOpen() const {
            return fd_ >= 0;
        }

    private:
        int fd_ = -1;
    };

}
