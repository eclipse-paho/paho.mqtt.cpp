// async_client.cpp

/*******************************************************************************
 * Copyright (c) 2013-2022 Frank Pagliughi <fpagliughi@mindspring.com>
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
 *    Frank Pagliughi - MQTT v5 support
 *******************************************************************************/

#include "mqtt/async_client.h"

#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>

#include "mqtt/disconnect_options.h"
#include "mqtt/message.h"
#include "mqtt/response_options.h"
#include "mqtt/token.h"
#include "mqtt/topic.h"

namespace mqtt {

/////////////////////////////////////////////////////////////////////////////

void async_client::create()
{
    int rc = MQTTASYNC_SUCCESS;

    const auto& opts = createOpts_;
    mqttVersion_ = opts.mqtt_version();

    // The C client, when created for v5, can accommodate any version for
    // connections. This leaves the version solely to the connection.
    //
    // But if messages can be queued before connecting, the C client needs to
    // have the actual version from the start. It's used to name the messages
    // in persistence, and if it changed, they would never be removed.
    auto copts{opts.opts_};
    if (!is_version_locked())
        copts.MQTTVersion = MQTTVERSION_5;

    auto serverURI = opts.get_server_uri();
    auto clientId = opts.get_client_id();

    const auto userp{std::get_if<iclient_persistence*>(&opts.persistence_)};

    if (std::get_if<no_persistence>(&opts.persistence_) || (userp && !*userp)) {
        rc = MQTTAsync_createWithOptions(
            &cli_, serverURI.c_str(), clientId.c_str(), MQTTCLIENT_PERSISTENCE_NONE, nullptr,
            &copts
        );
    }
    else if (const auto dir{std::get_if<string>(&opts.persistence_)}; dir) {
        rc = MQTTAsync_createWithOptions(
            &cli_, serverURI.c_str(), clientId.c_str(), MQTTCLIENT_PERSISTENCE_DEFAULT,
            const_cast<char*>(dir->c_str()), &copts
        );
    }
    else {
        persist_.reset(new MQTTClient_persistence{
            *userp, &iclient_persistence::persistence_open,
            &iclient_persistence::persistence_close, &iclient_persistence::persistence_put,
            &iclient_persistence::persistence_get, &iclient_persistence::persistence_remove,
            &iclient_persistence::persistence_keys, &iclient_persistence::persistence_clear,
            &iclient_persistence::persistence_containskey
        });

        rc = MQTTAsync_createWithOptions(
            &cli_, serverURI.c_str(), clientId.c_str(), MQTTCLIENT_PERSISTENCE_USER,
            persist_.get(), &copts
        );
    }
    // These are always installed, even if the application doesn't use them,
    // since they're needed to report a DISCONNECT from the server.
    if (rc == MQTTASYNC_SUCCESS)
        rc = MQTTAsync_setConnected(cli_, this, &async_client::on_connected);

    if (rc == MQTTASYNC_SUCCESS)
        rc = MQTTAsync_setConnectionLostCallback(
            cli_, this, &async_client::on_connection_lost
        );

    if (rc != MQTTASYNC_SUCCESS)
        throw exception(rc);
}

async_client::~async_client() { MQTTAsync_destroy(&cli_); }

// --------------------------------------------------------------------------
// MQTT version

bool async_client::is_version_locked() const
{
    const auto& copts = createOpts_.opts_;
    return createOpts_.is_mqtt_version_set() && to_bool(copts.sendWhileDisconnected) &&
           to_bool(copts.allowDisconnectedSendAtAnyTime);
}

void async_client::prepare_connect(connect_options& opts) const
{
    const int ver = createOpts_.mqtt_version();

    if (createOpts_.is_mqtt_version_set())
        opts.apply_client_version(ver);

    // A client created for any v3.x can use a specific one.
    const int connVer = opts.opts_.MQTTVersion;
    const bool anyV3 = (ver == MQTTVERSION_DEFAULT && connVer < MQTTVERSION_5);

    if (is_version_locked() && connVer != ver && !anyV3) {
        throw exception(
            MQTTASYNC_WRONG_MQTT_VERSION,
            "The MQTT version to connect is not the one used to create the client"
        );
    }

    // The C lib is very picky about version and clean start/session
    if (connVer < MQTTVERSION_5)
        opts.opts_.cleanstart = 0;
    else
        opts.opts_.cleansession = 0;
}

token_ptr async_client::start_connect(connect_options opts, token_ptr tok)
{
    // The C library silently ignores a connect request while connected,
    // so the token would never complete.
    if (is_connected())
        throw exception(MQTTASYNC_FAILURE, "Already connected");

    // TODO: We should update the MQTT version from the response
    //  	(when the server confirms the requested version)
    prepare_connect(opts);

    opts.set_token(tok);
    add_token(tok);

    // These need to be set before the connection can complete, since the
    // application could publish from a callback.
    const int prevVersion = mqttVersion_;
    const bool prevRequested = connectRequested_;

    mqttVersion_ = opts.opts_.MQTTVersion;
    connectRequested_ = true;

    // The C library's thread reads the token in on_connected().
    token_ptr prevTok;
    {
        guard g(lock_);
        prevTok = std::exchange(connTok_, tok);
    }

    // The previous options aren't replaced until the C library accepts the
    // request. If another connect is in progress, it rejects this one, and
    // the one in progress may still be using them.
    int rc = MQTTAsync_connect(cli_, &opts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        mqttVersion_ = prevVersion;
        connectRequested_ = prevRequested;
        {
            guard g(lock_);
            connTok_ = std::move(prevTok);
        }
        remove_token(tok);
        throw exception(rc);
    }

    // The C library copies the options, except for the HTTP headers, which
    // it keeps a pointer to. A move keeps them in place. (#395)
    guard g(lock_);
    connOpts_ = std::move(opts);
    return tok;
}

void async_client::check_publish_version() const
{
    const auto& copts = createOpts_.opts_;

    if (!connectRequested_ && !createOpts_.is_mqtt_version_set() &&
        to_bool(copts.sendWhileDisconnected) &&
        to_bool(copts.allowDisconnectedSendAtAnyTime)) {
        throw exception(
            MQTTASYNC_WRONG_MQTT_VERSION,
            "Publishing before connect() requires the MQTT version in the create options"
        );
    }
}

// --------------------------------------------------------------------------
// Class static callbacks.
// These are the callbacks directly from the C-lib. In each case the
// 'context' should be the address of the async_client object that
// registered the callback.

// Callback from the C library for when the client is initially
// connected or reconnected.
//
// Installed via MQTTAsync_setConnected()
//
// This is installed when the client is created. It calls the user callback
// and connected handler, and queues a connected event for the consumer.
void async_client::on_connected(void* context, char* cause)
{
    if (!context)
        return;

    async_client* cli = static_cast<async_client*>(context);

    // A disconnect is normally reported when the previous connection closes.
    // This is only in case the C library didn't tell us that it did.
    cli->report_disconnected();

    // For connect() and reconnect(), the C library completes the token
    // through its success callback before calling this, and an automatic
    // reconnect leaves the previous connect token as it was.
    token_ptr tok;
    connection_handler connHandler;
    thread_queue<event>* que;
    {
        guard g(cli->lock_);
        tok = cli->connTok_;
        connHandler = cli->connHandler_;
        que = cli->que_.get();
    }

    if (tok && !tok->is_complete())
        tok->on_success(nullptr);

    callback* cb = cli->userCallback_;

    if (cb || connHandler || que) {
        string cause_str = cause ? string{cause} : string{};

        if (cb)
            cb->connected(cause_str);

        if (connHandler)
            connHandler(cause_str);

        if (que) {
            try {
                que->put(connected_event{cause_str});
            }
            catch (const queue_closed&) {
            }
        }
    }
}

// Callback for when the connection is lost. This typically happens if the
// network goes down or if the server drops the connection.
//
// The C library (v1.3.17 and later) also calls this when a v5 server sends a
// DISCONNECT packet, after it calls on_disconnected() and then closes the
// connection. That is reported to the application as a disconnect, if it has
// a disconnected handler or is consuming events. Otherwise it's reported as a
// lost connection.
//
// This is called from the MQTTAsync_connectionLost registered when the
// client is created.
//
// It calls the registered handlers then, if there's a consumer queue, it
// places a 'connection lost' event in the queue to alert the consumer to a
// closed connection.
void async_client::on_connection_lost(void* context, char* cause)
{
    if (!context)
        return;

    async_client* cli = static_cast<async_client*>(context);

    if (cli->report_disconnected())
        return;

    callback* cb = cli->userCallback_;
    connection_handler connLostHandler;
    thread_queue<event>* que;
    {
        guard g(cli->lock_);
        connLostHandler = cli->connLostHandler_;
        que = cli->que_.get();
    }

    if (cb || connLostHandler || que) {
        string cause_str = cause ? string(cause) : string();

        if (cb)
            cb->connection_lost(cause_str);

        if (connLostHandler)
            connLostHandler(cause_str);

        if (que) {
            try {
                que->put(connection_lost_event{cause_str});
            }
            catch (const queue_closed&) {
            }
        }
    }
}

// Callback from the C lib for when a disconnect packet is received from
// the server.
//
// At this point the client still counts as connected, so the application
// couldn't reconnect from its handler. The C library closes the connection
// next, then calls on_connection_lost(), so this saves the information from
// the packet to be reported from there.
void async_client::on_disconnected(
    void* context, MQTTProperties* cprops, MQTTReasonCodes reasonCode
)
{
    if (!context)
        return;

    async_client* cli = static_cast<async_client*>(context);

    auto evt = std::make_unique<disconnected_event>();
    evt->props = properties(*cprops);
    evt->reasonCode = ReasonCode(reasonCode);

    {
        guard g(cli->lock_);
        cli->pendingDisconnect_ = std::move(evt);
    }

    // Without a connection to lose, on_connection_lost() won't be called.
    if (!cli->is_connected())
        cli->report_disconnected();
}

// Callback for when a subscribed message arrives.
// This is called from the MQTTAsync_messageArrived registered via
// MQTTAsync_setCallbacks().
int async_client::on_message_arrived(
    void* context, char* topicName, int topicLen, MQTTAsync_message* msg
)
{
    if (!context)
        return to_int(true);

    async_client* cli = static_cast<async_client*>(context);
    callback* cb = cli->userCallback_;
    message_handler msgHandler;
    thread_queue<event>* que;
    {
        guard g(cli->lock_);
        msgHandler = cli->msgHandler_;
        que = cli->que_.get();
    }

    if (cb || que || msgHandler) {
        size_t len = (topicLen == 0) ? strlen(topicName) : size_t(topicLen);

        string topic{topicName, len};
        auto m = message::create(std::move(topic), *msg);

        if (msgHandler)
            msgHandler(m);

        if (cb)
            cb->message_arrived(m);

        if (que) {
            try {
                que->put(m);
            }
            catch (const queue_closed&) {
            }
        }
    }

    MQTTAsync_freeMessage(&msg);
    MQTTAsync_free(topicName);
    return to_int(true);
}

// Callback from the C lib for when a registered updateConnectOptions
// needs to be called.
int async_client::on_update_connection(void* context, MQTTAsync_connectData* cdata)
{
    if (context) {
        async_client* cli = static_cast<async_client*>(context);
        update_connection_handler updateConnection;
        {
            guard g(cli->lock_);
            updateConnection = cli->updateConnectionHandler_;
        }

        if (updateConnection) {
            connect_data data(*cdata);
            if (updateConnection(data)) {
                // Copy username and password into newly allocated buffers.
                // The C lib will take ownership of the memory
                auto n = data.get_user_name().length();
                if (n > 0) {
                    char* username = static_cast<char*>(MQTTAsync_malloc(n + 1));
                    strncpy(username, data.get_user_name().c_str(), n + 1);
                    username[n] = '\0';
                    cdata->username = username;
                }
                else
                    cdata->username = nullptr;

                n = data.get_password().length();
                if (n > 0) {
                    char* passwd = static_cast<char*>(MQTTAsync_malloc(n));
                    memcpy(passwd, data.get_password().data(), n);
                    cdata->binarypwd.data = passwd;
                }
                else
                    cdata->binarypwd.data = nullptr;
                cdata->binarypwd.len = int(n);

                return to_int(true);
            }
        }
    }
    return 0;  // false
}

// --------------------------------------------------------------------------
// Private methods

// Reports a DISCONNECT packet from the server, if there is one that the
// application hasn't been told about.
//
// Returns true if it was reported, or false if there was nothing to report
// or the application doesn't have a disconnected handler or open queue.
bool async_client::report_disconnected()
{
    std::unique_ptr<disconnected_event> evt;
    disconnected_handler disconnectedHandler;
    thread_queue<event>* que;
    {
        guard g(lock_);
        evt = std::move(pendingDisconnect_);
        if (!evt)
            return false;
        disconnectedHandler = disconnectedHandler_;
        que = que_.get();
    }

    bool reported = false;

    if (disconnectedHandler) {
        reported = true;
        disconnectedHandler(evt->props, evt->reasonCode);
    }

    if (que) {
        try {
            que->put(std::move(*evt));
            reported = true;
        }
        catch (const queue_closed&) {
        }
    }

    return reported;
}

void async_client::add_token(token_ptr tok)
{
    if (tok) {
        guard g(lock_);
        pendingTokens_.push_back(tok);
    }
}

void async_client::add_token(delivery_token_ptr tok)
{
    if (tok) {
        guard g(lock_);
        pendingDeliveryTokens_.push_back(tok);
    }
}

// Note that we uniquely identify a token by the address of its raw pointer,
// since the message ID is not unique.

void async_client::remove_token(token* tok)
{
    if (!tok)
        return;

    guard g(lock_);
    for (auto p = pendingDeliveryTokens_.begin(); p != pendingDeliveryTokens_.end(); ++p) {
        if (p->get() == tok) {
            delivery_token_ptr dtok = *p;
            pendingDeliveryTokens_.erase(p);

            // If there's a user callback registered, we can now call
            // delivery_complete()

            if (userCallback_) {
                const_message_ptr msg = dtok->get_message();
                if (msg && msg->get_qos() > 0) {
                    callback* cb = userCallback_;
                    g.unlock();
                    cb->delivery_complete(dtok);
                }
            }
            return;
        }
    }
    for (auto p = pendingTokens_.begin(); p != pendingTokens_.end(); ++p) {
        if (p->get() == tok) {
            pendingTokens_.erase(p);
            return;
        }
    }
}

// --------------------------------------------------------------------------
// Callback management

void async_client::set_callback(callback& cb)
{
    // Don't hold the client's lock when calling the C library. It has a lock
    // of its own, which it holds when it calls our callbacks, and those take
    // the client's lock. So, doing that here could deadlock. (#356)
    //
    // The other C callbacks were installed when the client was created.
    check_ret(MQTTAsync_setCallbacks(
        cli_, this, &async_client::on_connection_lost, &async_client::on_message_arrived,
        nullptr /*&async_client::on_delivery_complete*/
    ));

    // Only replace the callback once the C library accepts the request, so
    // that a rejected one is never called.
    userCallback_ = &cb;
}

void async_client::disable_callbacks()
{
    // TODO: It would be nice to disable callbacks at the C library level,
    // but the setCallback function currently does not accept a nullptr for
    // the "message arrived" parameter. So, for now we send it an empty
    // lambda function.
    //
    // The disconnected handler isn't disabled by this, so a DISCONNECT from
    // the server still needs to be reported when the connection closes.
    int rc = MQTTAsync_setCallbacks(
        cli_, this,
        [](void* context, char*) {
            if (context)
                static_cast<async_client*>(context)->report_disconnected();
        },
        [](void*, char*, int, MQTTAsync_message*) -> int { return to_int(true); }, nullptr
    );

    if (rc != MQTTASYNC_SUCCESS)
        throw exception(rc);
}

// The handlers are read by the C library's threads, so they're swapped in
// under the client's lock. The previous one is destroyed after it's released.
//
// The C callback is installed first, and the handler only replaced if the
// C library accepts it, so a rejected handler is never called. The C library
// rejects a request while the client is connecting or disconnecting.

void async_client::set_connected_handler(connection_handler cb)
{
    // on_connected() is always installed, when the client is created.
    guard g(lock_);
    std::swap(connHandler_, cb);
}

void async_client::set_connection_lost_handler(connection_handler cb)
{
    // This is always installed when the client is created, but
    // disable_callbacks() replaces it.
    check_ret(
        ::MQTTAsync_setConnectionLostCallback(cli_, this, &async_client::on_connection_lost)
    );
    guard g(lock_);
    std::swap(connLostHandler_, cb);
}

void async_client::set_disconnected_handler(disconnected_handler cb)
{
    check_ret(::MQTTAsync_setDisconnected(cli_, this, &async_client::on_disconnected));
    guard g(lock_);
    std::swap(disconnectedHandler_, cb);
}

void async_client::set_message_callback(message_handler cb)
{
    check_ret(
        ::MQTTAsync_setMessageArrivedCallback(cli_, this, &async_client::on_message_arrived)
    );
    guard g(lock_);
    std::swap(msgHandler_, cb);
}

void async_client::set_update_connection_handler(update_connection_handler cb)
{
    check_ret(
        ::MQTTAsync_setUpdateConnectOptions(cli_, this, &async_client::on_update_connection)
    );
    guard g(lock_);
    std::swap(updateConnectionHandler_, cb);
}

// --------------------------------------------------------------------------
// Connect

token_ptr async_client::connect() { return connect(connect_options{}); }

token_ptr async_client::connect(connect_options opts)
{
    return start_connect(std::move(opts), token::create(token::Type::CONNECT, *this));
}

token_ptr async_client::connect(connect_options opts, void* userContext, iaction_listener& cb)
{
    return start_connect(
        std::move(opts), token::create(token::Type::CONNECT, *this, userContext, cb)
    );
}

// --------------------------------------------------------------------------
// Re-connect

token_ptr async_client::reconnect()
{
    token_ptr prevTok;
    connect_options opts;
    update_connection_handler updateConnection;
    {
        guard g(lock_);
        prevTok = connTok_;
        if (prevTok)
            opts = connOpts_;
        updateConnection = updateConnectionHandler_;
    }

    if (!prevTok)
        throw exception(MQTTASYNC_FAILURE, "Can't reconnect before a successful connect");

    // The C library silently ignores a connect request while connected,
    // so the token would never complete.
    if (is_connected())
        throw exception(MQTTASYNC_FAILURE, "Already connected");

    // As before an automatic reconnect, the application can update the
    // user name and password, such as to supply a new token.
    if (updateConnection) {
        connect_data data{opts.get_user_name(), opts.get_password()};
        if (updateConnection(data)) {
            auto userName = data.get_user_name();
            opts.set_user_name(userName.empty() ? string_ref{} : string_ref{userName});
            opts.set_password(data.get_password());
        }
    }

    // MQTTAsync_reconnect() can't report a failure, since the C library
    // clears the connect callbacks after the first connect completes. So
    // connect again with the previous options and a new token, which
    // installs both the success and failure callbacks. The new token
    // keeps the listener and context of the previous one.
    auto listener = prevTok->get_action_callback();
    auto tok = listener
                   ? token::create(
                         token::Type::CONNECT, *this, prevTok->get_user_context(), *listener
                     )
                   : token::create(token::Type::CONNECT, *this);

    return start_connect(std::move(opts), std::move(tok));
}

// --------------------------------------------------------------------------
// Disconnect

token_ptr async_client::disconnect(disconnect_options opts)
{
    auto tok = token::create(token::Type::DISCONNECT, *this);
    add_token(tok);

    opts.set_token(tok, mqttVersion_);

    int rc = MQTTAsync_disconnect(cli_, &opts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::disconnect(int timeout, void* userContext, iaction_listener& cb)
{
    auto tok = token::create(token::Type::DISCONNECT, *this, userContext, cb);
    add_token(tok);

    disconnect_options opts(timeout);
    opts.set_token(tok, mqttVersion_);

    int rc = MQTTAsync_disconnect(cli_, &opts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

// --------------------------------------------------------------------------
// Queries

delivery_token_ptr async_client::get_pending_delivery_token(int msgID) const
{
    // Messages with QOS=1 or QOS=2 that require a response/acknowledge should
    // have a non-zero 16-bit message ID. The library keeps the token objects
    // for all of these messages that are in flight. When the acknowledge comes
    // back from the broker, the C++ library can look up the token from the
    // msgID and signal it, indicating completion.

    if (msgID > 0) {
        guard g(lock_);
        const auto it = std::find_if(
            pendingDeliveryTokens_.cbegin(), pendingDeliveryTokens_.cend(),
            [msgID](const auto& t) { return t->get_message_id() == msgID; }
        );
        if (it != pendingDeliveryTokens_.end())
            return *it;
    }
    return delivery_token_ptr();
}

std::vector<delivery_token_ptr> async_client::get_pending_delivery_tokens() const
{
    std::vector<delivery_token_ptr> toks;
    guard g(lock_);
    for (const auto& t : pendingDeliveryTokens_) {
        if (t->get_message_id() > 0) {
            toks.push_back(t);
        }
    }
    return toks;
}

// --------------------------------------------------------------------------
// Publish

delivery_token_ptr async_client::publish(
    string_ref topic, const void* payload, size_t n, int qos, bool retained,
    const properties& props /*=properties()*/
)
{
    auto msg = message::create(std::move(topic), payload, n, qos, retained, props);
    return publish(std::move(msg));
}

delivery_token_ptr async_client::publish(
    string_ref topic, binary_ref payload, int qos, bool retained,
    const properties& props /*=properties()*/
)
{
    auto msg = message::create(std::move(topic), std::move(payload), qos, retained, props);
    return publish(std::move(msg));
}

delivery_token_ptr async_client::publish(
    string_ref topic, const void* payload, size_t n, int qos, bool retained,
    void* userContext, iaction_listener& cb
)
{
    auto msg = message::create(std::move(topic), payload, n, qos, retained);
    return publish(std::move(msg), userContext, cb);
}

delivery_token_ptr async_client::publish(const_message_ptr msg)
{
    msg->validate_topic();
    check_publish_version();

    auto tok = delivery_token::create(*this, msg);
    add_token(tok);

    delivery_response_options rspOpts(tok, mqttVersion_);

    int rc =
        MQTTAsync_sendMessage(cli_, msg->get_topic().c_str(), &(msg->msg_), &rspOpts.opts_);

    if (rc == MQTTASYNC_SUCCESS) {
        tok->set_message_id(rspOpts.opts_.token);
    }
    else {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

delivery_token_ptr async_client::publish(
    const_message_ptr msg, void* userContext, iaction_listener& cb
)
{
    msg->validate_topic();
    check_publish_version();

    delivery_token_ptr tok = delivery_token::create(*this, msg, userContext, cb);
    add_token(tok);

    delivery_response_options rspOpts(tok, mqttVersion_);

    int rc =
        MQTTAsync_sendMessage(cli_, msg->get_topic().c_str(), &(msg->msg_), &rspOpts.opts_);

    if (rc == MQTTASYNC_SUCCESS) {
        tok->set_message_id(rspOpts.opts_.token);
    }
    else {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

// --------------------------------------------------------------------------
// Subscribe

token_ptr async_client::subscribe(
    const string& topicFilter, int qos,
    const subscribe_options& opts /*=subscribe_options()*/,
    const properties& props /*=properties()*/
)
{
    validate_topic_filter(topicFilter);

    auto tok = token::create(token::Type::SUBSCRIBE, *this, topicFilter);
    tok->set_num_expected(0);  // Indicates non-array response for single val
    add_token(tok);

    auto rspOpts = response_options_builder(mqttVersion_)
                       .token(tok)
                       .subscribe_opts(opts)
                       .properties(props)
                       .finalize();

    int rc = MQTTAsync_subscribe(cli_, topicFilter.c_str(), qos, &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::subscribe(
    const string& topicFilter, int qos, void* userContext, iaction_listener& cb,
    const subscribe_options& opts /*=subscribe_options()*/,
    const properties& props /*=properties()*/
)
{
    validate_topic_filter(topicFilter);

    auto tok = token::create(token::Type::SUBSCRIBE, *this, topicFilter, userContext, cb);
    tok->set_num_expected(0);
    add_token(tok);

    auto rspOpts = response_options_builder(mqttVersion_)
                       .token(tok)
                       .subscribe_opts(opts)
                       .properties(props)
                       .finalize();

    int rc = MQTTAsync_subscribe(cli_, topicFilter.c_str(), qos, &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::subscribe(
    const_string_collection_ptr topicFilters, const qos_collection& qos,
    const std::vector<subscribe_options>& opts
    /*=std::vector<subscribe_options>()*/,
    const properties& props /*=properties()*/
)
{
    size_t n = topicFilters->size();
    validate_topic_filters(*topicFilters);

    if (n != qos.size())
        throw std::invalid_argument("Collection sizes don't match");

    auto tok = token::create(token::Type::SUBSCRIBE, *this, topicFilters);
    tok->set_num_expected(n);
    add_token(tok);

    auto rspOpts = response_options_builder(mqttVersion_)
                       .token(tok)
                       .subscribe_opts(opts)
                       .properties(props)
                       .finalize();

    int rc = MQTTAsync_subscribeMany(
        cli_, int(n), topicFilters->c_arr(), const_cast<int*>(qos.data()), &rspOpts.opts_
    );

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::subscribe(
    const_string_collection_ptr topicFilters, const qos_collection& qos, void* userContext,
    iaction_listener& cb,
    const std::vector<subscribe_options>& opts
    /*=std::vector<subscribe_options>()*/,
    const properties& props /*=properties()*/
)
{
    size_t n = topicFilters->size();
    validate_topic_filters(*topicFilters);

    if (n != qos.size())
        throw std::invalid_argument("Collection sizes don't match");

    auto tok = token::create(token::Type::SUBSCRIBE, *this, topicFilters, userContext, cb);
    tok->set_num_expected(n);
    add_token(tok);

    auto rspOpts = response_options_builder(mqttVersion_)
                       .token(tok)
                       .subscribe_opts(opts)
                       .properties(props)
                       .finalize();

    int rc = MQTTAsync_subscribeMany(
        cli_, int(n), topicFilters->c_arr(), const_cast<int*>(qos.data()), &rspOpts.opts_
    );

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

// --------------------------------------------------------------------------
// Unsubscribe

token_ptr async_client::
    unsubscribe(const string& topicFilter, const properties& props /*=properties()*/)
{
    validate_topic_filter(topicFilter);

    auto tok = token::create(token::Type::UNSUBSCRIBE, *this, topicFilter);
    tok->set_num_expected(0);  // Indicates non-array response for single val
    add_token(tok);

    auto rspOpts =
        response_options_builder(mqttVersion_).token(tok).properties(props).finalize();

    int rc = MQTTAsync_unsubscribe(cli_, topicFilter.c_str(), &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::unsubscribe(
    const_string_collection_ptr topicFilters, const properties& props /*=properties()*/
)
{
    size_t n = topicFilters->size();
    validate_topic_filters(*topicFilters);

    auto tok = token::create(token::Type::UNSUBSCRIBE, *this, topicFilters);
    tok->set_num_expected(n);
    add_token(tok);

    auto rspOpts =
        response_options_builder(mqttVersion_).token(tok).properties(props).finalize();

    int rc = MQTTAsync_unsubscribeMany(cli_, int(n), topicFilters->c_arr(), &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::unsubscribe(
    const_string_collection_ptr topicFilters, void* userContext, iaction_listener& cb,
    const properties& props /*=properties()*/
)
{
    size_t n = topicFilters->size();
    validate_topic_filters(*topicFilters);

    auto tok = token::create(token::Type::UNSUBSCRIBE, *this, topicFilters, userContext, cb);
    tok->set_num_expected(n);
    add_token(tok);

    auto rspOpts =
        response_options_builder(mqttVersion_).token(tok).properties(props).finalize();

    int rc = MQTTAsync_unsubscribeMany(cli_, int(n), topicFilters->c_arr(), &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

token_ptr async_client::unsubscribe(
    const string& topicFilter, void* userContext, iaction_listener& cb,
    const properties& props /*=properties()*/
)
{
    validate_topic_filter(topicFilter);

    auto tok = token::create(token::Type::UNSUBSCRIBE, *this, topicFilter, userContext, cb);
    add_token(tok);

    auto rspOpts =
        response_options_builder(mqttVersion_).token(tok).properties(props).finalize();

    int rc = MQTTAsync_unsubscribe(cli_, topicFilter.c_str(), &rspOpts.opts_);

    if (rc != MQTTASYNC_SUCCESS) {
        remove_token(tok);
        throw exception(rc);
    }

    return tok;
}

// --------------------------------------------------------------------------

void async_client::start_consuming()
{
    // Don't do anything if the consumer queue is already up.
    if (que_ && !que_->closed())
        return;

    // Make sure callbacks don't happen while we update the que, etc
    disable_callbacks();

    // TODO: Should we replace user callback?
    // userCallback_ = nullptr;

    // Once created, the queue is never replaced. A C library callback or a
    // consumer thread could still be using a queue that was closed by
    // stop_consuming(), so it is cleared and reopened instead.
    {
        guard g(lock_);
        if (que_) {
            que_->clear();
            que_->reopen();
        }
        else {
            que_.reset(new thread_queue<event>);
        }
    }

    int rc = MQTTAsync_setCallbacks(
        cli_, this, &async_client::on_connection_lost, &async_client::on_message_arrived,
        nullptr
    );

    check_ret(rc);
    check_ret(::MQTTAsync_setConnected(cli_, this, &async_client::on_connected));
    check_ret(::MQTTAsync_setDisconnected(cli_, this, &async_client::on_disconnected));
}

void async_client::stop_consuming()
{
    try {
        disable_callbacks();
        if (que_)
            que_->close();
    }
    catch (...) {
        if (que_)
            que_->close();
        throw;
    }
}

event async_client::consume_event()
{
    if (!que_)
        throw mqtt::exception(-1, "Consumer not started");

    event evt;
    try {
        evt = que_->get();
    }
    catch (queue_closed&) {
        evt = event{shutdown_event{}};
    }
    return evt;
}

bool async_client::try_consume_event(event* evt)
{
    if (!que_)
        throw mqtt::exception(-1, "Consumer not started");

    bool res = false;
    try {
        res = que_->try_get(evt);
    }
    catch (queue_closed&) {
        *evt = event{shutdown_event{}};
        res = true;
    }
    return res;
}

const_message_ptr async_client::consume_message()
{
    if (!que_)
        throw mqtt::exception(-1, "Consumer not started");

    // For backward compatibility we ignore the 'connected' events,
    // whereas disconnected/lost return an empty pointer.
    while (true) {
        auto evt = consume_event();

        if (const auto* pval = evt.get_message_if())
            return *pval;

        if (evt.is_any_disconnect())
            return const_message_ptr{};
    }
}

bool async_client::try_consume_message(const_message_ptr* msg)
{
    if (!que_)
        throw mqtt::exception(-1, "Consumer not started");

    event evt;

    while (true) {
        if (!try_consume_event(&evt))
            return false;

        if (const auto* pval = evt.get_message_if()) {
            *msg = std::move(*pval);
            break;
        }

        if (evt.is_any_disconnect()) {
            *msg = const_message_ptr{};
            break;
        }
    }
    return true;
}

/////////////////////////////////////////////////////////////////////////////
}  // namespace mqtt
