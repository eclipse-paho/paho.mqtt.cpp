// test_event.cpp
//
// Unit tests for the event class in the Paho MQTT C++ library.
//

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
 *
 * Contributors:
 *    Frank Pagliughi - Initial implementation
 *******************************************************************************/

#define UNIT_TESTS

#include "catch2_version.h"
#include "mqtt/event.h"

using namespace mqtt;

// Each event type should satisfy exactly one of the specific predicates.

TEST_CASE("event type predicates", "[event]")
{
    SECTION("message")
    {
        event evt{make_message("some/topic", "hello")};
        REQUIRE(evt.is_message());
        REQUIRE(!evt.is_connected());
        REQUIRE(!evt.is_connection_lost());
        REQUIRE(!evt.is_disconnected());
        REQUIRE(!evt.is_shutdown());
        REQUIRE(!evt.is_any_disconnect());
        REQUIRE(evt.get_message_if() != nullptr);
    }

    SECTION("connected")
    {
        event evt{connected_event{"connect onSuccess called"}};
        REQUIRE(evt.is_connected());
        REQUIRE(!evt.is_message());
        REQUIRE(!evt.is_connection_lost());
        REQUIRE(!evt.is_disconnected());
        REQUIRE(!evt.is_shutdown());
        REQUIRE(!evt.is_any_disconnect());
    }

    SECTION("connection lost")
    {
        event evt{connection_lost_event{"network failure"}};
        REQUIRE(evt.is_connection_lost());
        REQUIRE(!evt.is_message());
        REQUIRE(!evt.is_connected());
        REQUIRE(!evt.is_disconnected());
        REQUIRE(!evt.is_shutdown());
        REQUIRE(evt.is_any_disconnect());
    }

    SECTION("disconnected")
    {
        event evt{disconnected_event{properties{}, ReasonCode::SERVER_SHUTTING_DOWN}};
        REQUIRE(evt.is_disconnected());
        REQUIRE(!evt.is_message());
        REQUIRE(!evt.is_connected());
        REQUIRE(!evt.is_connection_lost());
        REQUIRE(!evt.is_shutdown());
        REQUIRE(evt.is_any_disconnect());
        REQUIRE(evt.get_disconnected_if() != nullptr);
    }

    SECTION("shutdown")
    {
        event evt{shutdown_event{}};
        REQUIRE(evt.is_shutdown());
        REQUIRE(!evt.is_message());
        REQUIRE(!evt.is_connected());
        REQUIRE(!evt.is_connection_lost());
        REQUIRE(!evt.is_disconnected());
        REQUIRE(evt.is_any_disconnect());
    }
}
