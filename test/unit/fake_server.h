// fake_server.h
//
// A minimal TCP server for unit tests that need a connection to stay in
// progress until the test decides how it ends. It accepts one client, and
// answers its CONNECT only when told to.
//
// It uses POSIX sockets, so the tests that need it are skipped on Windows.

/*******************************************************************************
 * Copyright (c) 2026 Frank Pagliughi <fpagliughi@mindspring.com>
 *
 * All rights reserved. This program and the accompanying materials
 * are made available under the terms of the Eclipse Public License v2.0
 * and Eclipse Distribution License v1.0 which accompany this distribution.
 *
 * The Eclipse Public License is available at
 *    http://www.eclipse.org/legal/epl-v20.html
 * and the Eclipse Distribution License is available at
 *   http://www.eclipse.org/org/documents/edl-v10.php.
 *******************************************************************************/

#ifndef __mqtt_test_fake_server_h
#define __mqtt_test_fake_server_h

#if !defined(_WIN32)
    #define MQTT_TEST_HAVE_FAKE_SERVER

    #include <arpa/inet.h>
    #include <netinet/in.h>
    #include <sys/socket.h>
    #include <unistd.h>

    #include <string>

namespace mqtt {
namespace test {

class fake_server
{
    int lsock_{-1};
    int csock_{-1};
    int port_{0};

public:
    fake_server()
    {
        lsock_ = ::socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        ::bind(lsock_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        ::listen(lsock_, 1);

        socklen_t len = sizeof(addr);
        ::getsockname(lsock_, reinterpret_cast<sockaddr*>(&addr), &len);
        port_ = ntohs(addr.sin_port);
    }

    ~fake_server()
    {
        close_client();
        if (lsock_ >= 0)
            ::close(lsock_);
    }

    std::string uri() const { return "tcp://127.0.0.1:" + std::to_string(port_); }

    // Accepts the client, and reads its CONNECT packet.
    bool accept()
    {
        csock_ = ::accept(lsock_, nullptr, nullptr);
        if (csock_ < 0)
            return false;
        char buf[512];
        return ::read(csock_, buf, sizeof(buf)) > 0;
    }

    // Accepts the connection with a v3.1.1 CONNACK.
    bool send_connack()
    {
        const unsigned char connack[] = {0x20, 0x02, 0x00, 0x00};
        return ::write(csock_, connack, sizeof(connack)) == sizeof(connack);
    }

    // Drops the connection, which the client sees as a lost connection.
    void close_client()
    {
        if (csock_ >= 0) {
            ::close(csock_);
            csock_ = -1;
        }
    }
};

}  // namespace test
}  // namespace mqtt

#endif  // !_WIN32
#endif  // __mqtt_test_fake_server_h
