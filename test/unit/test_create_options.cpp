// test_create_options.cpp
//
// Unit tests for the create_options class in the Paho MQTT C++ library.
//

/*******************************************************************************
 * Copyright (c) 2020 Frank Pagliughi <fpagliughi@mindspring.com>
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
 *    Frank Pagliughi - initial implementation and documentation
 *******************************************************************************/

#define UNIT_TESTS

#include <cstring>

#include "catch2_version.h"
#include "mock_async_client.h"
#include "mqtt/create_options.h"

using namespace mqtt;

// ----------------------------------------------------------------------
// Test the default constructor
// ----------------------------------------------------------------------

TEST_CASE("create_options default ctor", "[options]")
{
    mqtt::create_options opts;

    REQUIRE(!opts.get_send_while_disconnected());
    REQUIRE(!opts.get_delete_oldest_messages());

    REQUIRE(opts.get_restore_messages());
    REQUIRE(opts.get_persist_qos0());
}

TEST_CASE("create_options mqtt version", "[options]")
{
    // By default, the client can connect with any version
    create_options dflt;
    REQUIRE(dflt.mqtt_version() == MQTTVERSION_5);
    REQUIRE(!dflt.is_mqtt_version_set());

    create_options opts{MQTTVERSION_5};
    REQUIRE(opts.is_mqtt_version_set());

    dflt.set_mqtt_version(MQTTVERSION_3_1_1);
    REQUIRE(dflt.is_mqtt_version_set());

    REQUIRE(!create_options_builder().finalize().is_mqtt_version_set());
    REQUIRE(create_options_builder().mqtt_version(5).finalize().is_mqtt_version_set());

    // Copy & move

    create_options copy{opts};
    REQUIRE(copy.is_mqtt_version_set());

    create_options copyAsgn;
    copyAsgn = opts;
    REQUIRE(copyAsgn.is_mqtt_version_set());

    create_options moved{std::move(copy)};
    REQUIRE(moved.is_mqtt_version_set());

    create_options moveAsgn;
    moveAsgn = std::move(moved);
    REQUIRE(moveAsgn.is_mqtt_version_set());

    create_options withServer{"tcp://localhost:1883", "id", opts, NO_PERSISTENCE};
    REQUIRE(withServer.is_mqtt_version_set());
}

/////////////////////////////////////////////////////////////////////////////
//							create_options_builder
/////////////////////////////////////////////////////////////////////////////

// ----------------------------------------------------------------------
// Test the default constructor
// ----------------------------------------------------------------------

TEST_CASE("create_options_builder default ctor", "[options]")
{
    const auto opts = create_options_builder().finalize();

    REQUIRE(!opts.get_send_while_disconnected());
    REQUIRE(!opts.get_delete_oldest_messages());

    REQUIRE(opts.get_restore_messages());
    REQUIRE(opts.get_persist_qos0());
}

TEST_CASE("create_options_builder sets", "[options]")
{
    const auto opts = create_options_builder()
                          .send_while_disconnected()
                          .delete_oldest_messages()
                          .finalize();

    REQUIRE(opts.get_send_while_disconnected());
    REQUIRE(opts.get_delete_oldest_messages());

    REQUIRE(opts.get_restore_messages());
    REQUIRE(opts.get_persist_qos0());
}
