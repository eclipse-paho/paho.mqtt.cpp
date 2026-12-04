// test_reason_code.cpp
//
// Unit tests for the ReasonCode helpers in the Paho MQTT C++ library.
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

#include <sstream>

#include "catch2_version.h"
#include "mqtt/reason_code.h"

using namespace mqtt;

TEST_CASE("reason code to string", "[reason_code]")
{
    SECTION("known")
    {
        REQUIRE(to_string(ReasonCode::SUCCESS) == "SUCCESS");

        std::ostringstream os;
        os << ReasonCode::SERVER_SHUTTING_DOWN;
        REQUIRE(os.str() == "Server shutting down");
    }

    // A server could send a value that the library doesn't know about.
    SECTION("unknown")
    {
        auto rc = ReasonCode(0x7F);
        REQUIRE(to_string(rc) == "Unknown reason code (0x7F)");

        std::ostringstream os;
        os << rc;
        REQUIRE(os.str() == "Unknown reason code (0x7F)");
    }
}
