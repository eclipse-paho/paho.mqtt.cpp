// connect_options.cpp

/*******************************************************************************
 * Copyright (c) 2017-2024 Frank Pagliughi <fpagliughi@mindspring.com>
 * Copyright (c) 2016 Guilherme M. Ferreira <guilherme.maciel.ferreira@gmail.com>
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
 *    Frank Pagliughi - Copy and move operations. Bug fixes.
 *******************************************************************************/

#include "mqtt/connect_options.h"

#include <cstring>
#include <memory>

namespace mqtt {

// The longest string or binary field that can be sent in a CONNECT packet
constexpr size_t MAX_FIELD_LEN = 65535;

// Makes sure a field will fit in a CONNECT packet.
template <typename T>
static void validate_len(const buffer_ref<T>& buf, const char* what)
{
    if (!buf.empty() && buf.size() > MAX_FIELD_LEN)
        throw exception(MQTTASYNC_FAILURE, string{what} + " is longer than 65535 bytes");
}

// Overwrites memory in a way that the compiler can't optimize away.
static void secure_zero(void* p, size_t n)
{
    auto vp = static_cast<volatile unsigned char*>(p);
    while (n--) *vp++ = 0;
}

// Makes a private copy of a password, in a buffer that is cleared when the
// last reference to it is released. This keeps the password from lingering
// in freed memory after the options (and any copies of them) are gone.
static binary_ref secure_copy(const void* data, size_t n)
{
    auto deleter = [](const binary* p) {
        auto q = const_cast<binary*>(p);
        secure_zero(&(*q)[0], q->size());
        delete q;
    };
    auto pwd = new binary{static_cast<const char*>(data), n};
    return binary_ref{std::shared_ptr<const binary>(pwd, deleter)};
}

static binary_ref secure_copy(const binary_ref& pwd)
{
    return pwd.empty() ? pwd : secure_copy(pwd.data(), pwd.size());
}

/////////////////////////////////////////////////////////////////////////////

connect_options::connect_options(int ver /*=MQTTVERSION_DEFAULT*/)
{
    opts_ = (ver < MQTTVERSION_5) ? DFLT_C_STRUCT : DFLT_C_STRUCT5;
    opts_.MQTTVersion = ver;
    versionSet_ = (ver != MQTTVERSION_DEFAULT);
}

connect_options::connect_options(
    string_ref userName, binary_ref password, int ver /*=MQTTVERSION_DEFAULT*/
)
    : connect_options(ver)
{
    set_user_name(userName);
    set_password(password);
}

connect_options::connect_options(const connect_options& opt)
    : opts_(opt.opts_),
      userName_(opt.userName_),
      password_(opt.password_),
      tok_(opt.tok_),
      serverURIs_(opt.serverURIs_),
      props_(opt.props_),
      httpHeaders_(opt.httpHeaders_),
      httpProxy_(opt.httpProxy_),
      httpsProxy_(opt.httpsProxy_),
      versionSet_(opt.versionSet_)
{
    if (opts_.will)
        set_will(opt.will_);

    if (opts_.ssl)
        set_ssl(opt.ssl_);

    update_c_struct();
}

connect_options::connect_options(connect_options&& opt)
    : opts_(opt.opts_),
      will_(std::move(opt.will_)),
      ssl_(std::move(opt.ssl_)),
      userName_(std::move(opt.userName_)),
      password_(std::move(opt.password_)),
      tok_(std::move(opt.tok_)),
      serverURIs_(std::move(opt.serverURIs_)),
      props_(std::move(opt.props_)),
      httpHeaders_(std::move(opt.httpHeaders_)),
      httpProxy_(std::move(opt.httpProxy_)),
      httpsProxy_(std::move(opt.httpsProxy_)),
      versionSet_(opt.versionSet_)
{
    if (opts_.will)
        opts_.will = &will_.opts_;

    if (opts_.willProperties)
        opts_.willProperties = const_cast<MQTTProperties*>(&will_.props_.c_struct());

    if (opts_.ssl)
        opts_.ssl = &ssl_.opts_;

    update_c_struct();
}

// Unfortunately, with the existing implementation, there's no way to know
// if the (connect) properties, will and ssl options were set by looking at the C++ structs.
// In a major update, we can consider using a pointer or optional<> to
// indicate that they were set.
// But, for now, the copy and assignment operations must handle it manually
// by looking to see if the source C options pointer was set.
void connect_options::update_c_struct()
{
    opts_.username = c_str(userName_);

    // Password

    if (password_.empty()) {
        opts_.binarypwd.len = 0;
        opts_.binarypwd.data = nullptr;
    }
    else {
        opts_.binarypwd.len = (int)password_.size();
        opts_.binarypwd.data = password_.data();
    }

    // Token

    opts_.onSuccess = nullptr;
    opts_.onFailure = nullptr;

    opts_.onSuccess5 = nullptr;
    opts_.onFailure5 = nullptr;

    if (tok_) {
        if (opts_.MQTTVersion < MQTTVERSION_5) {
            opts_.onSuccess = &token::on_success;
            opts_.onFailure = &token::on_failure;
        }
        else {
            opts_.onSuccess5 = &token::on_success5;
            opts_.onFailure5 = &token::on_failure5;
        }
    }

    // Server URIs

    if (!serverURIs_ || serverURIs_->empty()) {
        opts_.serverURIcount = 0;
        opts_.serverURIs = nullptr;
    }
    else {
        opts_.serverURIcount = (int)serverURIs_->size();
        opts_.serverURIs = serverURIs_->c_arr();
    }

    // Connect Properties

    if (opts_.MQTTVersion >= MQTTVERSION_5)
        opts_.connectProperties = const_cast<MQTTProperties*>(&props_.c_struct());

    // HTTP Headers & Proxy

    opts_.httpHeaders = httpHeaders_.empty() ? nullptr : httpHeaders_.c_arr();
    opts_.httpProxy = c_str(httpProxy_);
    opts_.httpsProxy = c_str(httpsProxy_);
}

connect_options& connect_options::operator=(const connect_options& opt)
{
    if (&opt == this)
        return *this;

    opts_ = opt.opts_;

    if (opts_.will)
        set_will(opt.will_);

    if (opts_.ssl)
        set_ssl(opt.ssl_);

    userName_ = opt.userName_;
    password_ = opt.password_;

    tok_ = opt.tok_;
    serverURIs_ = opt.serverURIs_;
    props_ = opt.props_;

    httpHeaders_ = opt.httpHeaders_;
    httpProxy_ = opt.httpProxy_;
    httpsProxy_ = opt.httpsProxy_;
    versionSet_ = opt.versionSet_;

    update_c_struct();
    return *this;
}

connect_options& connect_options::operator=(connect_options&& opt)
{
    if (&opt == this)
        return *this;

    opts_ = opt.opts_;

    if (opts_.will)
        set_will(std::move(opt.will_));

    if (opts_.ssl)
        set_ssl(std::move(opt.ssl_));

    userName_ = std::move(opt.userName_);
    password_ = std::move(opt.password_);

    tok_ = std::move(opt.tok_);
    serverURIs_ = std::move(opt.serverURIs_);
    props_ = std::move(opt.props_);

    httpHeaders_ = std::move(opt.httpHeaders_);
    httpProxy_ = std::move(opt.httpProxy_);
    httpsProxy_ = std::move(opt.httpsProxy_);
    versionSet_ = opt.versionSet_;

    update_c_struct();
    return *this;
}

void connect_options::set_will(const will_options& will)
{
    will_ = will;
    opts_.will = &will_.opts_;
    opts_.willProperties = will_.get_properties().empty()
                               ? nullptr
                               : const_cast<MQTTProperties*>(&will_.props_.c_struct());
}

void connect_options::set_will(will_options&& will)
{
    will_ = will;
    opts_.will = &will_.opts_;
    opts_.willProperties = will_.get_properties().empty()
                               ? nullptr
                               : const_cast<MQTTProperties*>(&will_.props_.c_struct());
}

void connect_options::set_user_name(string_ref userName)
{
    validate_len(userName, "User name");
    userName_ = std::move(userName);
    opts_.username = c_str(userName_);
}

void connect_options::set_password(binary_ref password)
{
    validate_len(password, "Password");
    password_ = secure_copy(password);

    if (password_.empty()) {
        opts_.binarypwd.len = 0;
        opts_.binarypwd.data = nullptr;
    }
    else {
        opts_.binarypwd.len = (int)password_.size();
        opts_.binarypwd.data = password_.data();
    }
}

void connect_options::set_ssl(const ssl_options& ssl)
{
    ssl_ = ssl;
    opts_.ssl = &ssl_.opts_;
}

void connect_options::set_ssl(ssl_options&& ssl)
{
    ssl_ = ssl;
    opts_.ssl = &ssl_.opts_;
}

// Clean sessions only apply to MQTT v3, so force it there if set.
void connect_options::set_clean_session(bool clean)
{
    if (opts_.MQTTVersion < MQTTVERSION_5)
        opts_.cleansession = to_int(clean);
}

// Clean start only apply to MQTT v5, so force it there if set.
void connect_options::set_clean_start(bool cleanStart)
{
    if (opts_.MQTTVersion >= MQTTVERSION_5)
        opts_.cleanstart = to_int(cleanStart);
}

void connect_options::set_token(const token_ptr& tok)
{
    tok_ = tok;
    opts_.context = tok_.get();

    opts_.onSuccess = nullptr;
    opts_.onFailure = nullptr;

    opts_.onSuccess5 = nullptr;
    opts_.onFailure5 = nullptr;

    if (tok) {
        if (opts_.MQTTVersion < MQTTVERSION_5) {
            opts_.onSuccess = &token::on_success;
            opts_.onFailure = &token::on_failure;
        }
        else {
            opts_.onSuccess5 = &token::on_success5;
            opts_.onFailure5 = &token::on_failure5;
        }
    }
}

void connect_options::set_servers(const_string_collection_ptr serverURIs)
{
    if (serverURIs) {
        serverURIs_ = std::move(serverURIs);
        opts_.serverURIcount = (int)serverURIs_->size();
        opts_.serverURIs = serverURIs_->c_arr();
    }
    else {
        serverURIs_.reset();
        opts_.serverURIcount = 0;
        opts_.serverURIs = nullptr;
    }
}

void connect_options::set_mqtt_version(int mqttVersion)
{
    opts_.MQTTVersion = mqttVersion;
    versionSet_ = true;

    if (mqttVersion < MQTTVERSION_5)
        opts_.cleanstart = 0;
    else
        opts_.cleansession = 0;
}

void connect_options::apply_client_version(int ver)
{
    if (versionSet_) {
        // A request for any v3.x uses the specific one from the client
        if (opts_.MQTTVersion == MQTTVERSION_DEFAULT && ver < MQTTVERSION_5)
            opts_.MQTTVersion = ver;
        return;
    }

    const bool clean = to_bool(opts_.cleansession);
    set_mqtt_version(ver);

    if (ver >= MQTTVERSION_5) {
        // A v3 persistent session is the same as a v5 session that isn't
        // started clean, and doesn't expire.
        opts_.cleanstart = to_int(clean);
        // Unless the application already set an expiry interval.
        if (!clean && !props_.contains(property::SESSION_EXPIRY_INTERVAL))
            props_.add({property::SESSION_EXPIRY_INTERVAL, uint32_t(0xFFFFFFFF)});
        update_c_struct();
    }
}

void connect_options::set_automatic_reconnect(int minRetryInterval, int maxRetryInterval)
{
    opts_.automaticReconnect = to_int(true);
    opts_.minRetryInterval = minRetryInterval;
    opts_.maxRetryInterval = maxRetryInterval;
}

void connect_options::set_properties(const properties& props)
{
    props_ = props;
    opts_.connectProperties = const_cast<MQTTProperties*>(&props_.c_struct());
    opts_.MQTTVersion = MQTTVERSION_5;
    versionSet_ = true;
}

void connect_options::set_properties(properties&& props)
{
    props_ = std::move(props);
    opts_.connectProperties = const_cast<MQTTProperties*>(&props_.c_struct());
    opts_.MQTTVersion = MQTTVERSION_5;
    versionSet_ = true;
}

void connect_options::set_http_proxy(const string& httpProxy)
{
    httpProxy_ = httpProxy;
    opts_.httpProxy = c_str(httpProxy_);
}

void connect_options::set_https_proxy(const string& httpsProxy)
{
    httpsProxy_ = httpsProxy;
    opts_.httpsProxy = c_str(httpsProxy_);
}

/////////////////////////////////////////////////////////////////////////////
// connect_data

connect_data::connect_data() {}

connect_data::connect_data(string_ref userName) { set_user_name(std::move(userName)); }

connect_data::connect_data(string_ref userName, binary_ref password)
{
    set_user_name(std::move(userName));
    set_password(std::move(password));
}

connect_data::connect_data(const connect_data& other)
    : userName_(other.userName_), password_(other.password_)
{
    update_c_struct();
}

connect_data::connect_data(const MQTTAsync_connectData& cdata)
{
    if (cdata.binarypwd.data && cdata.binarypwd.len > 0)
        password_ = secure_copy(cdata.binarypwd.data, size_t(cdata.binarypwd.len));
    else
        password_ = binary_ref{binary{}};

    if (cdata.username)
        userName_ = string_ref(cdata.username, strlen(cdata.username));
    update_c_struct();
}

void connect_data::update_c_struct()
{
    data_.username = userName_.empty() ? nullptr : userName_.c_str();

    if (password_.empty()) {
        data_.binarypwd.len = 0;
        data_.binarypwd.data = nullptr;
    }
    else {
        data_.binarypwd.len = (int)password_.size();
        data_.binarypwd.data = password_.data();
    }
}

connect_data& connect_data::operator=(const connect_data& rhs)
{
    if (&rhs != this) {
        userName_ = rhs.userName_;
        password_ = rhs.password_;
        update_c_struct();
    }
    return *this;
}

void connect_data::set_user_name(string_ref userName)
{
    validate_len(userName, "User name");
    userName_ = std::move(userName);
    update_c_struct();
}

void connect_data::set_password(binary_ref password)
{
    validate_len(password, "Password");
    password_ = secure_copy(password);
    update_c_struct();
}

/////////////////////////////////////////////////////////////////////////////
}  // end namespace mqtt
