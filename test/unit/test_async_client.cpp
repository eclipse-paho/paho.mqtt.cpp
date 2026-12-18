// test_async_client.cpp
//
// Unit tests for the async_client class in the Paho MQTT C++ library.
//

/*******************************************************************************
 * Copyright (c) 2020-2024 Frank Pagliughi <fpagliughi@mindspring.com>
 * Copyright (c) 2017 Guilherme M. Ferreira <guilherme.maciel.ferreira@gmail.com>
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
 *    Guilherme M. Ferreira - initial implementation and documentation
 *    Frank Pagliughi - Converted to Catch2
 *******************************************************************************/
#define UNIT_TESTS

#include <atomic>
#include <chrono>
#include <future>
#include <thread>

#include "catch2_version.h"
#include "fake_server.h"
#include "mock_action_listener.h"
#include "mock_callback.h"
#include "mock_persistence.h"
#include "mqtt/async_client.h"
#include "mqtt/iasync_client.h"

using namespace mqtt;

/////////////////////////////////////////////////////////////////////////////

// NOTE: This test case requires network access. It uses one of
//  	 the public available MQTT brokers
#if defined(TEST_EXTERNAL_SERVER)
static const std::string GOOD_SERVER_URI{"tcp://mqtt.eclipseprojects.io:1883"};
static const std::string GOOD_SSL_SERVER_URI{"ssl://mqtt.eclipseprojects.io:1885"};
#else
static const std::string GOOD_SERVER_URI{"tcp://localhost:1883"};
static const std::string GOOD_SSL_SERVER_URI{"ssl://localhost:18885"};
#endif

static const std::string BAD_SERVER_URI{"one://invalid.address"};
static const std::string CLIENT_ID{"test_async_client"};
static const std::string TOPIC{"topic"};

static const persistence_type PERSISTENCE_DIR{"persist"};

static const int GOOD_QOS{0};
static const int BAD_QOS{3};
static const_string_collection_ptr TOPIC_COLL{
    string_collection::create({"topic0", "topic1", "topic2"})
};

static iasync_client::qos_collection GOOD_QOS_COLL{0, 1, 2};
static iasync_client::qos_collection BAD_QOS_COLL{BAD_QOS, 1, 2};

static const std::string PAYLOAD{"some payload"};
static const int TIMEOUT{1000};
static int CONTEXT{4};
static mock_action_listener listener;
static const bool RETAINED{false};

// Note: We could someday use this to generate client ID's to run
//    tests in parallel, keeping unique client ID's for each test
/*
static inline std::string test_client_id() {
    auto s = Catch::getResultCapture().getCurrentTestName();
    std::replace(s.begin(), s.end(), ' ', '_');
    return s.substr(0,22);
}
*/

//----------------------------------------------------------------------
// Test constructors async_client::async_client()
//----------------------------------------------------------------------

TEST_CASE("async_client user constructor 2 string_args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};

    REQUIRE(GOOD_SERVER_URI == cli.get_server_uri());
    REQUIRE(CLIENT_ID == cli.get_client_id());
}

TEST_CASE("async_client user constructor 2 string args failure", "[client]")
{
    int return_code = MQTTASYNC_SUCCESS;
    try {
        async_client cli{BAD_SERVER_URI, CLIENT_ID};
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_BAD_PROTOCOL == return_code);
}

TEST_CASE("async_client user constructor 3 string args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID, PERSISTENCE_DIR};

    REQUIRE(GOOD_SERVER_URI == cli.get_server_uri());
    REQUIRE(CLIENT_ID == cli.get_client_id());
}

TEST_CASE("async_client user constructor 3 args", "[client]")
{
    mock_persistence cp;
    async_client cli{GOOD_SERVER_URI, CLIENT_ID, &cp};

    REQUIRE(GOOD_SERVER_URI == cli.get_server_uri());
    REQUIRE(CLIENT_ID == cli.get_client_id());

    async_client cli_no_persistence{GOOD_SERVER_URI, CLIENT_ID, nullptr};

    REQUIRE(GOOD_SERVER_URI == cli_no_persistence.get_server_uri());
    REQUIRE(CLIENT_ID == cli_no_persistence.get_client_id());
}

//----------------------------------------------------------------------
// Test async_client::connect()
//----------------------------------------------------------------------

TEST_CASE("MQTT CONNECT notifies the action listener once", "[client][issue579]")
{
    struct connect_listener : callback, iaction_listener
    {
        std::atomic<int> successes{0};
        std::atomic<int> failures{0};
        std::atomic<int> connections{0};
        std::promise<void> initial_connection;
        std::promise<void> reconnection;

        void on_failure(const token&) override { ++failures; }
        void on_success(const token&) override { ++successes; }

        void connected(const std::string&) override
        {
            const auto count = ++connections;
            if (count == 1)
                initial_connection.set_value();
            else if (count == 2)
                reconnection.set_value();
        }
    } listener, late_listener;

    int version = MQTTVERSION_5;
    bool register_callback = true;
    SECTION("MQTT v5 with callback") {}
    SECTION("MQTT v5 without callback") { register_callback = false; }
    SECTION("MQTT v3.1.1 with callback") { version = MQTTVERSION_3_1_1; }

    auto connected = listener.initial_connection.get_future();
    auto reconnected = listener.reconnection.get_future();
    async_client cli{
        GOOD_SERVER_URI, "test_connect_issue579", create_options{version}, nullptr
    };
    if (register_callback)
        cli.set_callback(listener);

    const auto timeout = std::chrono::seconds{5};
    auto opts =
        version == MQTTVERSION_5
            ? connect_options_builder::v5().clean_start(true).finalize()
            : connect_options_builder().mqtt_version(version).clean_session(true).finalize();
    auto tok = cli.connect(opts, nullptr, listener);
    REQUIRE(tok->wait_for(timeout));
    if (register_callback)
        REQUIRE(connected.wait_for(timeout) == std::future_status::ready);
    REQUIRE(cli.disconnect()->wait_for(timeout));
    CHECK(listener.successes.load() == 1);
    CHECK(listener.failures.load() == 0);
    CHECK(listener.connections.load() == (register_callback ? 1 : 0));
    CHECK(tok->get_connect_response().get_mqtt_version() == version);

    if (register_callback) {
        auto reconnect_tok = cli.reconnect();
        REQUIRE(reconnect_tok->wait_for(timeout));
        REQUIRE(reconnected.wait_for(timeout) == std::future_status::ready);
        REQUIRE(cli.disconnect()->wait_for(timeout));
        CHECK(listener.successes.load() == 2);
        CHECK(listener.failures.load() == 0);
        CHECK(listener.connections.load() == 2);
    }

    tok->set_action_callback(late_listener);
    CHECK(late_listener.successes.load() == 1);
}

TEST_CASE("async_client connect 0 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    try {
        token_ptr conn_tok = cli.connect();
        REQUIRE(conn_tok);
        conn_tok->wait();
        REQUIRE(cli.is_connected());
    }
    catch (const std::exception& exc) {
        FAIL(std::string("Connection failure: ") + exc.what());
    }
}

TEST_CASE("async_client connect 1 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    connect_options co;
    token_ptr conn_tok{cli.connect(co)};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());
}

TEST_CASE("async_client connect 1 arg failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok;  //{ nullptr };
    connect_options co;
    will_options wo;
    wo.set_qos(BAD_QOS);  // Invalid QoS causes connection failure
    co.set_will(wo);
    int return_code = MQTTASYNC_SUCCESS;
    try {
        conn_tok = cli.connect(co);
        REQUIRE(conn_tok);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(nullptr == conn_tok);
    REQUIRE(!cli.is_connected());
    REQUIRE(MQTTASYNC_BAD_QOS == return_code);
}

TEST_CASE("async_client connect 2 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    mock_action_listener listener;
    token_ptr conn_tok{cli.connect(&CONTEXT, listener)};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());
    REQUIRE(CONTEXT == *static_cast<int*>(conn_tok->get_user_context()));
    REQUIRE(listener.succeeded());
}

TEST_CASE("async_client connect 3 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    connect_options co;
    mock_action_listener listener;
    token_ptr conn_tok{cli.connect(co, &CONTEXT, listener)};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());
    REQUIRE(CONTEXT == *static_cast<int*>(conn_tok->get_user_context()));
    REQUIRE(listener.succeeded());
}

TEST_CASE("async_client connect 3 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok;  //{ nullptr };
    connect_options co;
    will_options wo;
    wo.set_qos(BAD_QOS);  // Invalid QoS causes connection failure
    co.set_will(wo);
    mock_action_listener listener;
    int reasonCode = MQTTASYNC_SUCCESS;
    try {
        conn_tok = cli.connect(co, &CONTEXT, listener);
        REQUIRE(conn_tok);
        conn_tok->wait();
    }
    catch (mqtt::exception& ex) {
        reasonCode = ex.get_return_code();
    }
    REQUIRE(nullptr == conn_tok);
    REQUIRE(!cli.is_connected());
    REQUIRE(MQTTASYNC_BAD_QOS == reasonCode);
    // TODO Why listener.on_failure() is not called?
    // REQUIRE(listener.failed());
}

// The C library ignores a connect while connected, so the token would
// never complete. The client should throw instead.
TEST_CASE("async_client connect while connected", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(cli.connect()->wait_for(TIMEOUT));
    REQUIRE(cli.is_connected());

    REQUIRE_THROWS_AS(cli.connect(), mqtt::exception);

    mock_action_listener listener;
    REQUIRE_THROWS_AS(cli.connect(connect_options{}, &CONTEXT, listener), mqtt::exception);

    REQUIRE(cli.is_connected());
    cli.disconnect()->wait();
}

// A connect made while another is in progress is rejected by the C library.
// That must leave the client as it was, so that the first connect completes
// and the client can reconnect later with its options and listener.
TEST_CASE("async_client connect while connecting", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};

    mock_action_listener listener;
    auto tok = cli.connect(connect_options{}, &CONTEXT, listener);

    // Usually rejected as a connect in progress, but the first one could
    // already have finished.
    try {
        cli.connect();
        FAIL("The second connect() should throw");
    }
    catch (const mqtt::exception& exc) {
        if (!cli.is_connected())
            REQUIRE(exc.get_return_code() == MQTTASYNC_COMMAND_IGNORED);
    }

    REQUIRE(tok->wait_for(TIMEOUT));
    REQUIRE(cli.is_connected());
    REQUIRE(listener.succeeded());

    cli.disconnect()->wait();
    REQUIRE(!cli.is_connected());

    auto reconnTok = cli.reconnect();
    REQUIRE(reconnTok->wait_for(TIMEOUT));
    REQUIRE(cli.is_connected());
    REQUIRE(CONTEXT == *static_cast<int*>(reconnTok->get_user_context()));

    cli.disconnect()->wait();
}

// An improperly initialized SSL connect request should fail gracefully
TEST_CASE("async_client connect uninitialized ssl", "[client]")
{
    int reasonCode = MQTTASYNC_SUCCESS;
    try {
        // Compiled against a non-SSL library should throw here.
        async_client cli{GOOD_SSL_SERVER_URI, CLIENT_ID};

        connect_options opts;
        opts.set_keep_alive_interval(10);
        opts.set_clean_session(true);
        // Note that we're not setting SSL options.

        token_ptr tok;

        // Compiled against the SSL library should throw here
        tok = cli.connect(opts);
        tok->wait();
    }
    catch (mqtt::exception& ex) {
        reasonCode = ex.get_return_code();
    }
    REQUIRE(reasonCode != MQTTASYNC_SUCCESS);
}

//----------------------------------------------------------------------
// Test async_client::disconnect()
//----------------------------------------------------------------------

TEST_CASE("async_client disconnect 0 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client disconnect 1 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr disconn_tok{cli.disconnect(0)};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client disconnect 1 arg failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr disconn_tok;  //{ nullptr };
    int return_code = MQTTASYNC_SUCCESS;
    try {
        disconn_tok = cli.disconnect(0);
        REQUIRE(disconn_tok);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(!cli.is_connected());
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client disconnect 2 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    mock_action_listener listener;
    token_ptr disconn_tok{cli.disconnect(&CONTEXT, listener)};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
    REQUIRE(CONTEXT == *static_cast<int*>(disconn_tok->get_user_context()));
}

TEST_CASE("async_client disconnect 3 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    mock_action_listener listener;
    token_ptr disconn_tok{cli.disconnect(0, &CONTEXT, listener)};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
    REQUIRE(CONTEXT == *static_cast<int*>(disconn_tok->get_user_context()));
}

TEST_CASE("async_client disconnect 3 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr disconn_tok;  //{ nullptr };
    mock_action_listener listener;
    int return_code = MQTTASYNC_SUCCESS;
    try {
        disconn_tok = cli.disconnect(0, &CONTEXT, listener);
        REQUIRE(disconn_tok);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(!cli.is_connected());
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

//----------------------------------------------------------------------
// Test async_client::get_pending_delivery_token()
//----------------------------------------------------------------------

TEST_CASE("async_client get pending delivery token", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    REQUIRE(0 == GOOD_QOS_COLL[0]);
    REQUIRE(1 == GOOD_QOS_COLL[1]);
    REQUIRE(2 == GOOD_QOS_COLL[2]);

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    // NOTE: async_client::publish() is the only method that adds
    // delivery_token via async_client::add_token(delivery_token_ptr tok).
    // The other functions add token async_client::add_token(token_ptr tok).

    delivery_token_ptr token_pub;      // { nullptr };
    delivery_token_ptr token_pending;  // { nullptr };

    // NOTE: message IDs are 16-bit numbers sequentially incremented, from
    // 1 to 65535 (MAX_MSG_ID). See MQTTAsync_assignMsgId() at Paho MQTT C.
    int message_id = 1;

    // NOTE: All of the MQTT messages that require a response/acknowledge
    // should have a non-zero 16-bit message ID. This mainly applies to a
    // message with QOS=1 or QOS=2. The C++ library keeps a collection of
    // pointers to token objects for all of these messages that are in
    // flight. When the acknowledge comes back from the broker, the C++
    // library can look up the token from the msgID and signal it, indicating
    // completion.

    // Messages with QOS=2 are kept by the library
    message_ptr msg2{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[2], RETAINED)};
    token_pub = cli.publish(msg2);
    REQUIRE(token_pub);
    token_pending = cli.get_pending_delivery_token(message_id++);
    REQUIRE(token_pending);

    // Messages with QOS=1 are kept by the library
    message_ptr msg1{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[1], RETAINED)};
    token_pub = cli.publish(msg1);
    REQUIRE(token_pub);
    token_pending = cli.get_pending_delivery_token(message_id++);
    REQUIRE(token_pending);

    // NOTE: Messages with QOS=0 are fire-and-forget. These just get sent
    // to the broker without any tracking. Their tokens are signaled as
    // "complete" in the send function (by the calling thread).  So, as
    // soon as send returns, the message is considered completed. These
    // have a msgID that is always zero.

    // Messages with QOS=0 are NOT kept by the library
    message_ptr msg0{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[0], RETAINED)};
    token_pub = cli.publish(msg0);
    REQUIRE(token_pub);
    token_pending = cli.get_pending_delivery_token(message_id++);
    REQUIRE(!token_pending);

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client get pending delivery tokens", "[client]")
{
    // The messages are published before connecting, so that the server can't
    // acknowledge any of them before the pending tokens are counted.
    async_client cli{create_options_builder()
                         .server_uri(GOOD_SERVER_URI)
                         .client_id(CLIENT_ID)
                         .mqtt_version(MQTTVERSION_3_1_1)
                         .send_while_disconnected(true, true)
                         .finalize()};
    REQUIRE(!cli.is_connected());

    REQUIRE(0 == GOOD_QOS_COLL[0]);
    REQUIRE(1 == GOOD_QOS_COLL[1]);
    REQUIRE(2 == GOOD_QOS_COLL[2]);

    delivery_token_ptr token_pub;  // { nullptr };

    // NOTE: async_client::publish() is the only method that adds
    // delivery_token via async_client::add_token(delivery_token_ptr tok).
    // The other functions add token async_client::add_token(token_ptr tok).

    // Messages with QOS=0 are NOT kept by the library
    message_ptr msg0{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[0], RETAINED)};
    token_pub = cli.publish(msg0);
    REQUIRE(token_pub);

    // Messages with QOS=1 are kept by the library
    message_ptr msg1{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[1], RETAINED)};
    token_pub = cli.publish(msg1);
    REQUIRE(token_pub);

    // Messages with QOS=2 are kept by the library
    message_ptr msg2{message::create(TOPIC, PAYLOAD, GOOD_QOS_COLL[2], RETAINED)};
    token_pub = cli.publish(msg2);
    REQUIRE(token_pub);

    // NOTE: Only tokens for messages with QOS=1 and QOS=2 are kept. That's
    // why the vector's size does not account for QOS=0 message tokens
    std::vector<delivery_token_ptr> tokens_pending{cli.get_pending_delivery_tokens()};
    REQUIRE(2 == static_cast<int>(tokens_pending.size()));

    // Once connected, they're delivered and no longer pending.
    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    for (const auto& tok : tokens_pending) REQUIRE(tok->wait_for(5000));

    for (int i = 0; i < 100 && !cli.get_pending_delivery_tokens().empty(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    REQUIRE(cli.get_pending_delivery_tokens().empty());

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

//----------------------------------------------------------------------
// Test async_client::publish()
//----------------------------------------------------------------------

TEST_CASE("async_client publish 2 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    message_ptr msg{message::create(TOPIC, PAYLOAD)};
    delivery_token_ptr token_pub{cli.publish(msg)};
    REQUIRE(token_pub);
    token_pub->wait_for(TIMEOUT);

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client publish 2 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        message_ptr msg{message::create(TOPIC, PAYLOAD)};
        delivery_token_ptr token_pub{cli.publish(msg)};
        REQUIRE(token_pub);
        token_pub->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client publish 4 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    message_ptr msg{message::create(TOPIC, PAYLOAD)};
    mock_action_listener listener;
    delivery_token_ptr token_pub{cli.publish(msg, &CONTEXT, listener)};
    REQUIRE(token_pub);
    token_pub->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(token_pub->get_user_context()));

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client publish 4 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        message_ptr msg{message::create(TOPIC, PAYLOAD)};
        mock_action_listener listener;
        delivery_token_ptr token_pub{cli.publish(msg, &CONTEXT, listener)};
        REQUIRE(token_pub);
        token_pub->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client publish 5 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    const void* payload{PAYLOAD.data()};
    const size_t payload_size{PAYLOAD.size()};
    delivery_token_ptr token_pub{
        cli.publish(TOPIC, payload, payload_size, GOOD_QOS, RETAINED)
    };
    REQUIRE(token_pub);
    token_pub->wait_for(TIMEOUT);

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client publish 7 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    const void* payload{PAYLOAD.c_str()};
    const size_t payload_size{PAYLOAD.size()};
    mock_action_listener listener;
    delivery_token_ptr token_pub{
        cli.publish(TOPIC, payload, payload_size, GOOD_QOS, RETAINED, &CONTEXT, listener)
    };
    REQUIRE(token_pub);
    token_pub->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(token_pub->get_user_context()));

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

//----------------------------------------------------------------------
// Test async_client::set_callback()
//----------------------------------------------------------------------

TEST_CASE("async_client set callback", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    mock_callback cb;
    cli.set_callback(cb);

    // REQUIRE(cb.delivery_complete_called);
}

//----------------------------------------------------------------------
// Test async_client::subscribe()
//----------------------------------------------------------------------

TEST_CASE("async_client subscribe single topic 2 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr sub_tok{cli.subscribe(TOPIC, GOOD_QOS)};
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client subscribe single topic 2 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr sub_tok{cli.subscribe(TOPIC, BAD_QOS)};
        REQUIRE(sub_tok);
        sub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client subscribe single topic 4 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    mock_action_listener listener;
    token_ptr sub_tok{cli.subscribe(TOPIC, GOOD_QOS, &CONTEXT, listener)};
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(sub_tok->get_user_context()));

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client subscribe single topic 4 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        mock_action_listener listener;
        token_ptr sub_tok{cli.subscribe(TOPIC, BAD_QOS, &CONTEXT, listener)};
        REQUIRE(sub_tok);
        sub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client subscribe many topics 2 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    cli.connect()->wait();
    REQUIRE(cli.is_connected());

    try {
        cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL)->wait_for(TIMEOUT);
    }
    catch (const mqtt::exception& exc) {
        FAIL(exc.what());
    }

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

// There was an odd failure when subscribe_many was given a single topic.
TEST_CASE("async_client subscribe many topics 2 args_single", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    cli.connect()->wait();
    REQUIRE(cli.is_connected());

    mqtt::const_string_collection_ptr TOPIC_1_COLL{
        mqtt::string_collection::create({"TOPIC0"})
    };
    iasync_client::qos_collection GOOD_QOS_1_COLL{0};
    try {
        cli.subscribe(TOPIC_1_COLL, GOOD_QOS_1_COLL)->wait_for(TIMEOUT);
    }
    catch (const mqtt::exception& exc) {
        FAIL(exc.what());
    }

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client subscribe many topics 2 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    try {
        token_ptr sub_tok{cli.subscribe(TOPIC_COLL, BAD_QOS_COLL)};
        REQUIRE(sub_tok);
        sub_tok->wait_for(TIMEOUT);
    }
    catch (const mqtt::exception& /*ex*/) {
        // REQUIRE(MQTTASYNC_BAD_QOS == ex.get_return_code());
    }

    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr sub_tok{cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL)};
        REQUIRE(sub_tok);
        sub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client subscribe many topics 4 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    mock_action_listener listener;
    token_ptr sub_tok{cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL, &CONTEXT, listener)};
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(sub_tok->get_user_context()));

    token_ptr disconn_tok{cli.disconnect()};
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client subscribe many topics 4 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    mock_action_listener listener;

    try {
        cli.subscribe(TOPIC_COLL, BAD_QOS_COLL, &CONTEXT, listener)->wait_for(TIMEOUT);
    }
    catch (const mqtt::exception& /*ex*/) {
        // REQUIRE(MQTTASYNC_BAD_QOS == ex.get_return_code());
    }

    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr sub_tok{cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL, &CONTEXT, listener)};
        REQUIRE(sub_tok);
        sub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

//----------------------------------------------------------------------
// Test async_client::unsubscribe()
//----------------------------------------------------------------------

TEST_CASE("async_client unsubscribe single topic 1 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok = cli.connect();
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr sub_tok = cli.subscribe(TOPIC, 1);
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);

    token_ptr unsub_tok = cli.unsubscribe(TOPIC);
    REQUIRE(unsub_tok);
    sub_tok->wait_for(TIMEOUT);

    token_ptr disconn_tok = cli.disconnect();
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client unsubscribe single topic 1 arg failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr unsub_tok{cli.unsubscribe(TOPIC)};
        REQUIRE(unsub_tok);
        unsub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client unsubscribe single topic 3 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok = cli.connect();
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr sub_tok = cli.subscribe(TOPIC, 1);
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);

    mock_action_listener listener;
    token_ptr unsub_tok = cli.unsubscribe(TOPIC, &CONTEXT, listener);
    REQUIRE(unsub_tok);
    unsub_tok->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(unsub_tok->get_user_context()));

    token_ptr disconn_tok = cli.disconnect();
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client unsubscribe single topic 3 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        mock_action_listener listener;
        token_ptr unsub_tok{cli.unsubscribe(TOPIC, &CONTEXT, listener)};
        REQUIRE(unsub_tok);
        unsub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client unsubscribe many topics 1 arg", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok = cli.connect();
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr sub_tok = cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL);
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);

    token_ptr unsub_tok = cli.unsubscribe(TOPIC_COLL);
    REQUIRE(unsub_tok);
    unsub_tok->wait_for(TIMEOUT);

    token_ptr disconn_tok = cli.disconnect();
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client unsubscribe many topics 1 arg_failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr unsub_tok{cli.unsubscribe(TOPIC_COLL)};
        REQUIRE(unsub_tok);
        unsub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

TEST_CASE("async_client unsubscribe many topics 3 args", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    token_ptr conn_tok = cli.connect();
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    token_ptr sub_tok = cli.subscribe(TOPIC_COLL, GOOD_QOS_COLL);
    REQUIRE(sub_tok);
    sub_tok->wait_for(TIMEOUT);

    mock_action_listener listener;
    token_ptr unsub_tok = cli.unsubscribe(TOPIC_COLL, &CONTEXT, listener);
    REQUIRE(unsub_tok);
    unsub_tok->wait_for(TIMEOUT);
    REQUIRE(CONTEXT == *static_cast<int*>(unsub_tok->get_user_context()));

    token_ptr disconn_tok = cli.disconnect();
    REQUIRE(disconn_tok);
    disconn_tok->wait();
    REQUIRE(!cli.is_connected());
}

TEST_CASE("async_client unsubscribe many topics 3 args failure", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    mock_action_listener listener;
    int return_code = MQTTASYNC_SUCCESS;
    try {
        token_ptr unsub_tok{cli.unsubscribe(TOPIC_COLL, &CONTEXT, listener)};
        REQUIRE(unsub_tok);
        unsub_tok->wait_for(TIMEOUT);
    }
    catch (mqtt::exception& ex) {
        return_code = ex.get_return_code();
    }
    REQUIRE(MQTTASYNC_DISCONNECTED == return_code);
}

// Invalid topics are rejected before anything is passed to the C library,
// so these checks work on a client that is not connected.

TEST_CASE("async_client rejects invalid topics", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(!cli.is_connected());

    // Runs the operation and returns the error code that it threw
    auto return_code = [](auto op) {
        try {
            op();
        }
        catch (const mqtt::exception& ex) {
            return ex.get_return_code();
        }
        return int(MQTTASYNC_SUCCESS);
    };

    const std::string NUL_TOPIC{"tenant/a\0/x", 12};
    const std::string LONG_TOPIC(65536, 'x');

    SECTION("publish")
    {
        auto pub = [&](const std::string& top) {
            return return_code([&] { cli.publish(message::create(top, PAYLOAD)); });
        };

        REQUIRE(pub(NUL_TOPIC) == MQTTASYNC_TOPICNAME_TRUNCATED);
        REQUIRE(pub(LONG_TOPIC) == MQTTASYNC_FAILURE);
        REQUIRE(pub("a/+/b") == MQTTASYNC_FAILURE);
        REQUIRE(pub("a/#") == MQTTASYNC_FAILURE);
        REQUIRE(pub("") == MQTTASYNC_FAILURE);

        // These are valid, so fail only because we're not connected
        REQUIRE(pub(TOPIC) == MQTTASYNC_DISCONNECTED);
        REQUIRE(pub(std::string(65535, 'x')) == MQTTASYNC_DISCONNECTED);

        // An empty topic is OK with a Topic Alias
        auto msg = message::create("", PAYLOAD);
        msg->set_properties({{property::TOPIC_ALIAS, 1}});
        REQUIRE(return_code([&] { cli.publish(msg); }) == MQTTASYNC_DISCONNECTED);

        // With a listener
        mock_action_listener listener;
        REQUIRE(return_code([&] {
                    cli.publish(message::create(NUL_TOPIC, PAYLOAD), nullptr, listener);
                }) == MQTTASYNC_TOPICNAME_TRUNCATED);

        // The reason code says what's wrong
        try {
            cli.publish(message::create("a/#", PAYLOAD));
            FAIL("Expected an exception");
        }
        catch (const mqtt::exception& ex) {
            REQUIRE(ex.get_reason_code() == ReasonCode::TOPIC_NAME_INVALID);
        }
    }

    SECTION("subscribe")
    {
        REQUIRE(return_code([&] {
                    cli.subscribe(NUL_TOPIC, GOOD_QOS);
                }) == MQTTASYNC_TOPICNAME_TRUNCATED);
        REQUIRE(return_code([&] {
                    cli.subscribe(LONG_TOPIC, GOOD_QOS);
                }) == MQTTASYNC_FAILURE);

        auto coll = string_collection::create({"a/#", NUL_TOPIC});
        iasync_client::qos_collection qos{0, 0};
        REQUIRE(return_code([&] {
                    cli.subscribe(coll, qos);
                }) == MQTTASYNC_TOPICNAME_TRUNCATED);

        // Wildcards are fine in filters
        REQUIRE(return_code([&] {
                    cli.subscribe("a/+/#", GOOD_QOS);
                }) == MQTTASYNC_DISCONNECTED);
    }

    SECTION("unsubscribe")
    {
        REQUIRE(return_code([&] {
                    cli.unsubscribe(NUL_TOPIC);
                }) == MQTTASYNC_TOPICNAME_TRUNCATED);

        auto coll = string_collection::create({"a/#", LONG_TOPIC});
        REQUIRE(return_code([&] { cli.unsubscribe(coll); }) == MQTTASYNC_FAILURE);
    }
}

// A failed reconnect must complete its token with the failure, and the
// new token keeps the listener from the original connect. This uses a
// server that refuses the connection, so no broker is needed.

TEST_CASE("async_client reconnect failure completes token", "[client]")
{
    struct counting_listener : public iaction_listener
    {
        std::atomic<int> nsuccess{0}, nfailure{0};
        void on_success(const token&) override { ++nsuccess; }
        void on_failure(const token&) override { ++nfailure; }
    };

    async_client cli{"tcp://localhost:1", CLIENT_ID};

    REQUIRE_THROWS_AS(cli.reconnect(), mqtt::exception);

    counting_listener listener;
    auto connTok = cli.connect(connect_options{}, &CONTEXT, listener);
    REQUIRE_THROWS_AS(connTok->wait_for(5000), mqtt::exception);
    REQUIRE(listener.nfailure == 1);

    auto tok = cli.reconnect();
    REQUIRE(tok);
    // This throws when the token completes with the failure. If it timed
    // out, it would return false instead.
    REQUIRE_THROWS_AS(tok->wait_for(5000), mqtt::exception);
    REQUIRE(tok->get_return_code() != MQTTASYNC_SUCCESS);

    REQUIRE(tok->get_action_callback() == &listener);
    REQUIRE(tok->get_user_context() == &CONTEXT);
    REQUIRE(listener.nfailure == 2);
    REQUIRE(listener.nsuccess == 0);
}

// A reconnect gets a new token, completed with the CONNACK from the new
// connection, rather than the previous one.

TEST_CASE("async_client reconnect", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};

    auto connOpts = connect_options{};

    SECTION("no automatic reconnect") { connOpts.set_automatic_reconnect(false); }

    // This used to fail after a manual disconnect, with automatic
    // reconnect enabled.
    SECTION("automatic reconnect") { connOpts.set_automatic_reconnect(true); }

    auto connTok = cli.connect(connOpts);
    connTok->wait();
    REQUIRE(cli.is_connected());

    // Can't reconnect while connected
    REQUIRE_THROWS_AS(cli.reconnect(), mqtt::exception);

    cli.disconnect()->wait();
    REQUIRE(!cli.is_connected());

    auto tok = cli.reconnect();
    REQUIRE(tok);
    REQUIRE(tok != connTok);
    REQUIRE(tok->wait_for(5000));
    REQUIRE(cli.is_connected());

    auto rsp = tok->get_connect_response();
    REQUIRE(!rsp.get_server_uri().empty());

    cli.disconnect()->wait();
}

// The event consume functions throw if consuming wasn't started, rather
// than dereferencing a null queue.

TEST_CASE("async_client consume event without consumer", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    event evt;

    const auto TEN_MS = std::chrono::milliseconds(10);

    REQUIRE_THROWS_AS(cli.consume_event(), mqtt::exception);
    REQUIRE_THROWS_AS(cli.try_consume_event(&evt), mqtt::exception);
    REQUIRE_THROWS_AS(cli.try_consume_event_for(&evt, TEN_MS), mqtt::exception);
    REQUIRE_THROWS_AS(cli.try_consume_event_for(TEN_MS), mqtt::exception);

    auto until = std::chrono::steady_clock::now() + TEN_MS;
    REQUIRE_THROWS_AS(cli.try_consume_event_until(&evt, until), mqtt::exception);
    REQUIRE_THROWS_AS(cli.try_consume_event_until(until), mqtt::exception);
}

// The connect listener is called once per connect, even when a callback
// is set, and isn't called again for an automatic reconnect. This uses a
// second client with the same client ID to take over the session, which
// makes the broker drop the first client so that it reconnects.

TEST_CASE("async_client connect listener called once", "[client]")
{
    struct counter : public iaction_listener, public callback
    {
        std::atomic<int> nsuccess{0}, nfailure{0}, nconnected{0};
        void on_success(const token&) override { ++nsuccess; }
        void on_failure(const token&) override { ++nfailure; }
        void connected(const string&) override { ++nconnected; }
    };

    const std::string ID{"test_async_client_connect_once"};

    auto wait_until = [](auto pred) {
        for (int i = 0; i < 100 && !pred(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        return pred();
    };

    counter cnt;
    async_client cli{GOOD_SERVER_URI, ID};
    cli.set_callback(cnt);

    auto connOpts = connect_options_builder()
                        .automatic_reconnect(std::chrono::seconds(1), std::chrono::seconds(2))
                        .finalize();

    cli.connect(connOpts, nullptr, cnt)->wait();
    REQUIRE(wait_until([&] { return cnt.nconnected == 1; }));
    REQUIRE(cnt.nsuccess == 1);

    // Take over the session, then let the first client reconnect
    {
        async_client other{GOOD_SERVER_URI, ID};
        other.connect()->wait();
        REQUIRE(wait_until([&] { return !cli.is_connected(); }));
        try {
            other.disconnect()->wait();
        }
        catch (const mqtt::exception&) {
        }
    }

    REQUIRE(wait_until([&] { return cnt.nconnected == 2 && cli.is_connected(); }));
    REQUIRE(cnt.nsuccess == 1);
    REQUIRE(cnt.nfailure == 0);

    cli.disconnect()->wait();
}

// If the client is created to allow it, messages can be published before the
// client is connected. They're buffered, then sent in order when it connects.
// That requires the MQTT version when creating the client, which is then the
// only one that can be used to connect.

static create_options early_create_options(int ver, const persistence_type& persist)
{
    return create_options_builder()
        .server_uri(GOOD_SERVER_URI)
        .client_id("test_async_client_pub_early")
        .persistence(persist)
        .mqtt_version(ver)
        .send_while_disconnected(true, true)
        .max_buffered_messages(10)
        .finalize();
}

static int connect_error(async_client& cli, const connect_options& opts)
{
    try {
        cli.connect(opts)->wait();
    }
    catch (const mqtt::exception& exc) {
        return exc.get_return_code();
    }
    return MQTTASYNC_SUCCESS;
}

// reconnect() lets the update connection handler change the user name and
// password, as the C library does before an automatic reconnect.

TEST_CASE("async_client reconnect calls update connection handler", "[client]")
{
    async_client cli{GOOD_SERVER_URI, "test_async_client_reconnect_update"};

    auto opts = connect_options_builder().user_name("user1").password("pass1").finalize();

    int ncalls = 0;
    string prevName, prevPasswd;

    SECTION("with new credentials")
    {
        cli.set_update_connection_handler([&](connect_data& data) {
            ++ncalls;
            prevName = data.get_user_name();
            prevPasswd = data.get_password().to_string();
            data.set_user_name("user2");
            data.set_password("pass2");
            return true;
        });

        REQUIRE(cli.connect(opts)->wait_for(TIMEOUT));
        REQUIRE(ncalls == 0);
        REQUIRE(cli.disconnect()->wait_for(TIMEOUT));

        REQUIRE(cli.reconnect()->wait_for(TIMEOUT));
        REQUIRE(cli.is_connected());
        REQUIRE(ncalls == 1);
        REQUIRE(prevName == "user1");
        REQUIRE(prevPasswd == "pass1");

        auto newOpts = cli.get_connect_options();
        REQUIRE(newOpts.get_user_name() == "user2");
        REQUIRE(newOpts.get_password().to_string() == "pass2");
    }

    SECTION("keeping the credentials")
    {
        cli.set_update_connection_handler([&](connect_data&) {
            ++ncalls;
            return false;
        });

        REQUIRE(cli.connect(opts)->wait_for(TIMEOUT));
        REQUIRE(cli.disconnect()->wait_for(TIMEOUT));

        REQUIRE(cli.reconnect()->wait_for(TIMEOUT));
        REQUIRE(ncalls == 1);
        REQUIRE(cli.get_connect_options().get_user_name() == "user1");
    }

    cli.disconnect()->wait_for(TIMEOUT);
}

// With the version from the create options, a v5 session that isn't
// started clean gets a session expiry interval, unless the application
// already set one. Two would be a protocol error.

TEST_CASE("async_client connect keeps session expiry interval", "[client]")
{
    async_client cli{create_options_builder()
                         .server_uri(GOOD_SERVER_URI)
                         .client_id("test_async_client_session_expiry")
                         .mqtt_version(MQTTVERSION_5)
                         .finalize()};

    connect_options opts;
    opts.set_clean_session(false);
    opts.get_properties().add({property::SESSION_EXPIRY_INTERVAL, 60});

    REQUIRE(cli.connect(opts)->wait_for(TIMEOUT));
    REQUIRE(cli.mqtt_version() == MQTTVERSION_5);

    const auto connOpts = cli.get_connect_options();
    const auto& props = connOpts.get_properties();
    REQUIRE(props.count(property::SESSION_EXPIRY_INTERVAL) == 1);
    REQUIRE(get<uint32_t>(props, property::SESSION_EXPIRY_INTERVAL) == 60);

    cli.disconnect()->wait_for(TIMEOUT);
}

#if defined(MQTT_TEST_HAVE_FAKE_SERVER)

// The handlers can be set while connecting. The C library rejects some of
// those requests then, but that must leave the previous handler in place.

TEST_CASE("async_client set handlers while connecting", "[client]")
{
    test::fake_server srv;
    async_client cli{srv.uri(), "test_async_client_handlers_connecting"};

    std::atomic<int> nconn1{0}, nconn2{0}, nlost1{0}, nlost2{0};
    cli.set_connection_lost_handler([&](const string&) { ++nlost1; });

    auto tok = cli.connect(
        connect_options_builder().connect_timeout(std::chrono::seconds(5)).finalize()
    );
    REQUIRE(srv.accept());

    // The connected handler can always be set
    cli.set_connected_handler([&](const string&) { ++nconn1; });
    REQUIRE_NOTHROW(cli.set_connected_handler([&](const string&) { ++nconn2; }));

    // This one is rejected, and the previous one kept
    bool rejected = false;
    try {
        cli.set_connection_lost_handler([&](const string&) { ++nlost2; });
    }
    catch (const mqtt::exception&) {
        rejected = true;
    }

    REQUIRE(srv.send_connack());
    REQUIRE(tok->wait_for(TIMEOUT));
    for (int i = 0; i < 100 && nconn2 == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

    REQUIRE(nconn1 == 0);
    REQUIRE(nconn2 == 1);

    srv.close_client();
    for (int i = 0; i < 100 && nlost1 + nlost2 == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));

    if (rejected) {
        REQUIRE(nlost1 == 1);
        REQUIRE(nlost2 == 0);
    }
    else {
        REQUIRE(nlost1 == 0);
        REQUIRE(nlost2 == 1);
    }
}

#endif

// Setting the callback while a connection completes on another thread used to
// deadlock. (#356) Doing it at the wrong moment fails, but that must not
// remove the callback that was already set.

TEST_CASE("async_client set callback while connecting", "[client]")
{
    struct counter : public callback
    {
        std::atomic<int> nconnected{0};
        void connected(const string&) override { ++nconnected; }
    };

    constexpr int N = 100;

    counter cb;
    async_client cli{GOOD_SERVER_URI, "test_async_client_set_callback"};
    cli.set_callback(cb);

    std::atomic<bool> done{false};
    std::thread thr{[&] {
        while (!done) {
            try {
                cli.set_callback(cb);
            }
            catch (const mqtt::exception&) {
            }
            std::this_thread::yield();
        }
    }};

    int nconnect = 0;
    for (int i = 0; i < N; ++i) {
        if (!cli.connect()->wait_for(5000))
            break;
        ++nconnect;
        cli.disconnect()->wait_for(5000);
    }
    done = true;
    thr.join();

    REQUIRE(nconnect == N);
    REQUIRE(cb.nconnected == N);
}

TEST_CASE("async_client publish before connected", "[client]")
{
    using std::chrono::milliseconds;

    const std::string EARLY_TOPIC{"paho/cpp/test/publish_before_connected"};
    const int N_MSG = 5;

    SECTION("not allowed by default")
    {
        async_client cli{GOOD_SERVER_URI, CLIENT_ID};
        REQUIRE_THROWS_AS(cli.publish(EARLY_TOPIC, "0", 1, 1, false), mqtt::exception);
    }

    SECTION("requires a version")
    {
        auto createOpts = create_options_builder()
                              .server_uri(GOOD_SERVER_URI)
                              .client_id(CLIENT_ID)
                              .send_while_disconnected(true, true)
                              .finalize();
        async_client cli{createOpts};

        int rc = MQTTASYNC_SUCCESS;
        try {
            cli.publish(EARLY_TOPIC, "0", 1, 1, false);
        }
        catch (const mqtt::exception& exc) {
            rc = exc.get_return_code();
        }
        REQUIRE(rc == MQTTASYNC_WRONG_MQTT_VERSION);
        REQUIRE(cli.get_pending_delivery_tokens().empty());

        // But it's fine once a connection is requested
        auto connTok = cli.connect(connect_options::v5());
        auto tok = cli.publish(EARLY_TOPIC, "0", 1, 1, false);
        connTok->wait();
        REQUIRE(tok->wait_for(milliseconds(5000)));
        cli.disconnect()->wait();
    }

    SECTION("buffered, sent once, and removed from persistence")
    {
        for (int ver : {MQTTVERSION_DEFAULT, MQTTVERSION_3_1_1, MQTTVERSION_5}) {
            CAPTURE(ver);

            async_client sub{GOOD_SERVER_URI, "test_async_client_sub_early"};
            sub.start_consuming();
            sub.connect()->wait();
            sub.subscribe(EARLY_TOPIC, 1)->wait();

            mock_persistence persist;
            {
                async_client cli{early_create_options(ver, &persist)};
                std::vector<delivery_token_ptr> toks;

                for (int i = 0; i < N_MSG; ++i)
                    toks.push_back(cli.publish(EARLY_TOPIC, std::to_string(i), 1, false));

                // Nothing can be sent yet
                REQUIRE(!cli.is_connected());
                for (const auto& tok : toks) REQUIRE(!tok->is_complete());
                REQUIRE(persist.keys().size() == size_t(N_MSG));

                // This uses the version from the create options
                cli.connect()->wait();
                REQUIRE(cli.mqtt_version() == ver);

                for (const auto& tok : toks) REQUIRE(tok->wait_for(milliseconds(5000)));
                cli.disconnect()->wait();
            }

            for (int i = 0; i < N_MSG; ++i) {
                const_message_ptr msg;
                REQUIRE(sub.try_consume_message_for(&msg, milliseconds(5000)));
                REQUIRE(msg);
                REQUIRE(msg->to_string() == std::to_string(i));
            }

            // Nothing is left to be sent again by the next client
            REQUIRE(persist.keys().size() == 0);
            sub.disconnect()->wait();
        }
    }

    SECTION("can't connect with another version")
    {
        const int WRONG = MQTTASYNC_WRONG_MQTT_VERSION;
        {
            async_client cli{early_create_options(MQTTVERSION_5, NO_PERSISTENCE)};
            REQUIRE(connect_error(cli, connect_options::v3()) == WRONG);
            REQUIRE(connect_error(cli, connect_options(MQTTVERSION_3_1_1)) == WRONG);
            REQUIRE(cli.mqtt_version() == MQTTVERSION_5);

            // The client is still usable
            REQUIRE(connect_error(cli, connect_options::v5()) == MQTTASYNC_SUCCESS);
            cli.disconnect()->wait();
        }
        {
            async_client cli{early_create_options(MQTTVERSION_3_1_1, NO_PERSISTENCE)};
            REQUIRE(connect_error(cli, connect_options::v5()) == WRONG);
            REQUIRE(connect_error(cli, connect_options(MQTTVERSION_3_1)) == WRONG);

            // Any v3 is a match
            REQUIRE(connect_error(cli, connect_options::v3()) == MQTTASYNC_SUCCESS);
            REQUIRE(cli.mqtt_version() == MQTTVERSION_3_1_1);
            cli.disconnect()->wait();
        }
    }
}

// The mock persistence throws when removing a key that doesn't exist, which the
// C library does for every acknowledged message.

TEST_CASE("async_client publish with user persistence", "[client]")
{
    for (int ver : {MQTTVERSION_3_1_1, MQTTVERSION_5}) {
        for (int qos : {0, 1, 2}) {
            CAPTURE(ver, qos);

            mock_persistence persist;
            async_client cli{GOOD_SERVER_URI, CLIENT_ID, &persist};
            cli.connect(connect_options(ver))->wait();

            auto tok = cli.publish("paho/cpp/test/user_persistence", "hi", 2, qos, false);
            REQUIRE(tok->wait_for(std::chrono::milliseconds(5000)));
            REQUIRE(persist.keys().size() == 0);

            cli.disconnect()->wait();
        }
    }
}

// If the connect options don't have a version, the one from the create options
// is used.

TEST_CASE("async_client connect version", "[client]")
{
    const auto NO_VER = connect_options{};

    auto connect_version = [](async_client& cli, const connect_options& opts) {
        int ver = cli.connect(opts)->get_connect_response().get_mqtt_version();
        REQUIRE(cli.mqtt_version() == ver);
        cli.disconnect()->wait();
        return ver;
    };

    SECTION("no create version")
    {
        async_client cli{GOOD_SERVER_URI, CLIENT_ID};
        REQUIRE(connect_version(cli, connect_options::v5()) == MQTTVERSION_5);
        REQUIRE(connect_error(cli, NO_VER) == MQTTASYNC_SUCCESS);
        REQUIRE(cli.mqtt_version() == MQTTVERSION_DEFAULT);
        cli.disconnect()->wait();
    }

    SECTION("create version")
    {
        async_client cli5{GOOD_SERVER_URI, CLIENT_ID, create_options(MQTTVERSION_5)};
        REQUIRE(connect_version(cli5, NO_VER) == MQTTVERSION_5);

        // An explicit version in the connect options is still used
        REQUIRE(
            connect_version(cli5, connect_options(MQTTVERSION_3_1_1)) == MQTTVERSION_3_1_1
        );

        async_client cli4{GOOD_SERVER_URI, CLIENT_ID, create_options(MQTTVERSION_3_1_1)};
        REQUIRE(connect_version(cli4, connect_options::v5()) == MQTTVERSION_5);
        REQUIRE(connect_version(cli4, NO_VER) == MQTTVERSION_3_1_1);
    }

    SECTION("clean session is kept for v5")
    {
        async_client cli{
            GOOD_SERVER_URI, "test_async_client_session", create_options(MQTTVERSION_5)
        };
        const auto keep = connect_options_builder().clean_session(false).finalize();

        auto session_present = [&cli](const connect_options& opts) {
            bool present = cli.connect(opts)->get_connect_response().is_session_present();
            REQUIRE(cli.mqtt_version() == MQTTVERSION_5);
            cli.disconnect()->wait();
            return present;
        };

        session_present(NO_VER);
        REQUIRE(!session_present(keep));
        REQUIRE(session_present(keep));

        // Clean again, and don't leave a session on the server
        REQUIRE(!session_present(NO_VER));
        REQUIRE(!session_present(NO_VER));
    }
}

// When a v5 server sends a DISCONNECT, the application is told about it once:
// through the disconnected handler or consumer queue if it uses them, or
// otherwise as a lost connection. This uses a second client with the same
// client ID to take over the session.

TEST_CASE("async_client v5 server disconnect", "[client]")
{
    using std::chrono::milliseconds;

    struct counter : public callback
    {
        std::atomic<int> nlost{0};
        void connection_lost(const string&) override { ++nlost; }
    };

    const std::string ID{"test_async_client_v5_disconnect"};
    const auto connOpts = connect_options_builder::v5().finalize();

    auto wait_until = [](auto pred) {
        for (int i = 0; i < 100 && !pred(); ++i)
            std::this_thread::sleep_for(milliseconds(50));
        return pred();
    };

    async_client cli{GOOD_SERVER_URI, ID, create_options(MQTTVERSION_5)};

    auto take_over = [&] {
        async_client other{GOOD_SERVER_URI, ID, create_options(MQTTVERSION_5)};
        other.connect(connOpts)->wait();
        REQUIRE(wait_until([&] { return !cli.is_connected(); }));
        other.disconnect()->wait();
    };

    SECTION("callback only")
    {
        counter cb;
        cli.set_callback(cb);
        cli.connect(connOpts)->wait();

        take_over();
        REQUIRE(wait_until([&] { return cb.nlost > 0; }));
        std::this_thread::sleep_for(milliseconds(250));
        REQUIRE(cb.nlost == 1);
    }

    SECTION("callback and handlers")
    {
        counter cb;
        std::atomic<int> nlost{0}, ndisconnected{0};
        std::atomic<ReasonCode> reason{ReasonCode::SUCCESS};

        cli.set_callback(cb);
        cli.set_connection_lost_handler([&](const string&) { ++nlost; });
        cli.set_disconnected_handler([&](const properties&, ReasonCode rc) {
            reason = rc;
            ++ndisconnected;
        });
        cli.connect(connOpts)->wait();

        take_over();
        REQUIRE(wait_until([&] { return ndisconnected > 0; }));
        std::this_thread::sleep_for(milliseconds(250));
        REQUIRE(ndisconnected == 1);
        REQUIRE(cb.nlost == 0);
        REQUIRE(nlost == 0);
        REQUIRE(reason == ReasonCode::SESSION_TAKEN_OVER);
    }

    // The connection is already closed when the handler is called, so it can
    // use the reason code to decide whether to reconnect, and then do it.
    SECTION("reconnect from disconnected handler")
    {
        std::atomic<int> nlost{0}, ndisconnected{0}, nfail{0};
        std::atomic<bool> connected{false};

        cli.set_connection_lost_handler([&](const string&) { ++nlost; });
        cli.set_disconnected_handler([&](const properties&, ReasonCode rc) {
            connected = cli.is_connected();
            try {
                if (rc == ReasonCode::SESSION_TAKEN_OVER)
                    cli.reconnect();
            }
            catch (const std::exception&) {
                ++nfail;
            }
            ++ndisconnected;
        });
        cli.connect(connOpts)->wait();

        // The client reconnects each time, which disconnects the other one.
        for (int i = 1; i <= 3; ++i) {
            async_client other{GOOD_SERVER_URI, ID, create_options(MQTTVERSION_5)};
            other.connect(connOpts)->wait();

            REQUIRE(wait_until([&] { return ndisconnected == i; }));
            REQUIRE(!connected);
            REQUIRE(nfail == 0);
            REQUIRE(wait_until([&] { return cli.is_connected(); }));
            REQUIRE(wait_until([&] { return !other.is_connected(); }));
        }

        std::this_thread::sleep_for(milliseconds(250));
        REQUIRE(cli.is_connected());
        REQUIRE(ndisconnected == 3);
        REQUIRE(nlost == 0);
        cli.disconnect()->wait();
    }

    // Stopping the consumer doesn't disable the disconnected handler
    SECTION("disconnected handler after consuming")
    {
        std::atomic<int> ndisconnected{0};
        cli.set_disconnected_handler([&](const properties&, ReasonCode) { ++ndisconnected; });
        cli.start_consuming();
        cli.connect(connOpts)->wait();
        cli.stop_consuming();

        take_over();
        REQUIRE(wait_until([&] { return ndisconnected > 0; }));
        std::this_thread::sleep_for(milliseconds(250));
        REQUIRE(ndisconnected == 1);
    }

    // Each connection is reported on its own, even without anything to
    // handle the 'connected' notification.
    SECTION("connection lost handler, repeated")
    {
        std::atomic<int> nlost{0};
        cli.set_connection_lost_handler([&](const string&) { ++nlost; });

        for (int i = 1; i <= 2; ++i) {
            cli.connect(connOpts)->wait();
            take_over();
            REQUIRE(wait_until([&] { return nlost == i; }));
            std::this_thread::sleep_for(milliseconds(250));
            REQUIRE(nlost == i);
        }
    }

    // The queue gets a single event for each disconnect, and the connection
    // lost handler isn't called.
    SECTION("consumer queue")
    {
        std::atomic<int> nlost{0};
        cli.set_connection_lost_handler([&](const string&) { ++nlost; });
        cli.start_consuming();

        for (int i = 1; i <= 2; ++i) {
            event evt;
            cli.connect(connOpts)->wait();
            REQUIRE(cli.try_consume_event_for(&evt, milliseconds(5000)));
            REQUIRE(evt.is_connected());

            take_over();
            REQUIRE(cli.try_consume_event_for(&evt, milliseconds(5000)));
            REQUIRE(evt.is_disconnected());
            REQUIRE(evt.get_disconnected().reasonCode == ReasonCode::SESSION_TAKEN_OVER);

            REQUIRE(!cli.try_consume_event_for(&evt, milliseconds(250)));
            REQUIRE(nlost == 0);
        }
    }

    SECTION("consume message")
    {
        cli.start_consuming();
        cli.connect(connOpts)->wait();
        take_over();

        // A single null message for the disconnect
        const_message_ptr msg = message::create("hello", "hi");
        REQUIRE(cli.try_consume_message_for(&msg, milliseconds(5000)));
        REQUIRE(!msg);
        REQUIRE(!cli.try_consume_message_for(&msg, milliseconds(250)));
    }
}

// A v3 server can't send a DISCONNECT, so the queue gets a 'connection
// lost' event.

TEST_CASE("async_client v3 connection lost event", "[client]")
{
    using std::chrono::milliseconds;
    const std::string ID{"test_async_client_v3_lost"};

    async_client cli{GOOD_SERVER_URI, ID};
    cli.start_consuming();
    cli.connect()->wait();

    event evt;
    REQUIRE(cli.try_consume_event_for(&evt, milliseconds(5000)));
    REQUIRE(evt.is_connected());

    async_client other{GOOD_SERVER_URI, ID};
    other.connect()->wait();

    REQUIRE(cli.try_consume_event_for(&evt, milliseconds(5000)));
    REQUIRE(evt.is_connection_lost());
    REQUIRE(!cli.try_consume_event_for(&evt, milliseconds(250)));

    other.disconnect()->wait();
}

TEST_CASE("async_client consumer timeout", "[client]")
{
    // This just compiling shows #343 fixed.
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    cli.start_consuming();
    cli.try_consume_message_until(std::chrono::steady_clock::now());
}

TEST_CASE("async_client consumer restart", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    REQUIRE(cli.consumer_closed());

    SECTION("stop and restart")
    {
        cli.start_consuming();
        REQUIRE(!cli.consumer_closed());

        cli.stop_consuming();
        REQUIRE(cli.consumer_closed());
        REQUIRE(cli.consumer_done());

        // Restarting gives an open, empty queue
        cli.start_consuming();
        REQUIRE(!cli.consumer_closed());
        REQUIRE(0 == cli.consumer_queue_size());

        event evt;
        REQUIRE(!cli.try_consume_event(&evt));
        cli.stop_consuming();
    }

    // A consumer blocked in the queue when it is closed must be able to
    // finish with the queue, even if the consumer is restarted right away.
    SECTION("restart with a blocked consumer")
    {
        for (int i = 0; i < 20; ++i) {
            cli.start_consuming();

            std::atomic<bool> started{false};
            event evt;
            std::thread thr([&] {
                started = true;
                evt = cli.consume_event();
            });

            while (!started) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));

            // The consumer must see the shutdown, even though the queue
            // is open again by the time it wakes up.
            cli.stop_consuming();
            cli.start_consuming();

            thr.join();
            REQUIRE(evt.is_shutdown());
        }
    }
}

// The 'connected' event that is queued on connect is not a message, and
// should be skipped while waiting for one.

TEST_CASE("async_client consume message skips connected event", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    cli.start_consuming();

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());

    // expect connected_event to be in the queue now
    REQUIRE(1 == cli.consumer_queue_size());

    const_message_ptr msg;

    SECTION("until")
    {
        auto timeout = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        REQUIRE(!cli.try_consume_message_until(&msg, timeout));
        REQUIRE(!msg);
        REQUIRE(0 == cli.consumer_queue_size());
    }

    SECTION("for")
    {
        REQUIRE(!cli.try_consume_message_for(&msg, std::chrono::milliseconds(250)));
        REQUIRE(!msg);
        REQUIRE(0 == cli.consumer_queue_size());
    }

    cli.stop_consuming();
    cli.disconnect()->wait();
}

TEST_CASE("async_client consumer queue size", "[client]")
{
    async_client cli{GOOD_SERVER_URI, CLIENT_ID};
    cli.start_consuming();
    REQUIRE(0 == cli.consumer_queue_size());

    token_ptr conn_tok{cli.connect()};
    REQUIRE(conn_tok);
    conn_tok->wait();
    REQUIRE(cli.is_connected());
    // expect connected_event to be in the queue now
    REQUIRE(1 == cli.consumer_queue_size());
    event e;
    REQUIRE(cli.try_consume_event(&e));
    REQUIRE(0 == cli.consumer_queue_size());

    cli.stop_consuming();
    cli.disconnect()->wait();
}
