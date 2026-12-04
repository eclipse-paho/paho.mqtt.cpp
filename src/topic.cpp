// topic.cpp

/*******************************************************************************
 * Copyright (c) 2013-2025Frank Pagliughi <fpagliughi@mindspring.com>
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

#include "mqtt/topic.h"

#include <algorithm>

#include "mqtt/async_client.h"

namespace mqtt {

/////////////////////////////////////////////////////////////////////////////
//  							topic
/////////////////////////////////////////////////////////////////////////////

// This is just a string split around '/'
std::vector<string> topic::split(const string& s)
{
    std::vector<std::string> v;

    if (s.empty())
        return v;

    const auto delim = '/';
    string::size_type startPos = 0, pos;

    do {
        pos = s.find(delim, startPos);
        auto n = (pos == string::npos) ? pos : (pos - startPos);
        v.push_back(s.substr(startPos, n));
        startPos = pos + 1;
    } while (pos != string::npos);

    return v;
}

delivery_token_ptr topic::publish(const void* payload, size_t n)
{
    return cli_.publish(name_, payload, n, qos_, retained_);
}

delivery_token_ptr topic::publish(const void* payload, size_t n, int qos, bool retained)
{
    return cli_.publish(name_, payload, n, qos, retained);
}

delivery_token_ptr topic::publish(binary_ref payload)
{
    return cli_.publish(name_, std::move(payload), qos_, retained_);
}

delivery_token_ptr topic::publish(binary_ref payload, int qos, bool retained)
{
    return cli_.publish(name_, std::move(payload), qos, retained);
}

token_ptr topic::subscribe(const subscribe_options& opts)
{
    return cli_.subscribe(name_, qos_, opts);
}

/////////////////////////////////////////////////////////////////////////////
//  						topic_filter
/////////////////////////////////////////////////////////////////////////////

// If the filter has wildcards, we store the separate fields in a vector,
// otherwise matching is a simple string comparison, so we just save the
// filter as the whole string.
topic_filter::topic_filter(const string& filter)
{
    if (has_wildcards(filter)) {
        filter_ = topic::split(filter);
    }
    else {
        filter_ = filter;
    }
}

// Remember, from the v5 spec:
// "All Topic Names and Topic Filters MUST be at least one character long"
// [MQTT-4.7.3-1]
//
// So, an empty filter can't match anything, and is technically an
// error.

bool topic_filter::has_wildcards(const string& filter)
{
    if (filter.empty())
        return false;

    // A '#' should only be the last char, if present
    if (filter.back() == '#')
        return true;

    return filter.find('+') != string::npos;
}

bool topic_filter::has_wildcards() const
{
    // We parsed for wildcards on construction.
    // Plain string means no wildcards.
    return !std::holds_alternative<string>(filter_);
}

// See if the topic matches this filter.
bool topic_filter::matches(const string& topic) const
{
    // If the filter string doesn't contain any wildcards,
    // then a match is a simple string comparison...
    if (const string* pval = std::get_if<string>(&filter_)) {
        return *pval == topic;
    }

    // ...otherwise we compare individual fields.

    auto fields = std::get<std::vector<string>>(filter_);
    auto n = fields.size();

    if (n == 0) {
        return false;
    }

    auto topic_fields = topic::split(topic);
    auto nt = topic_fields.size();

    // Filter can't match a topic that is shorter
    if (n > nt && !(n == nt + 1 && fields.back() == "#")) {
        return false;
    }

    // Might match a longer topic, but only with '#' wildcard
    if (nt > n && fields.back() != "#") {
        return false;
    }

    // Topics starting with '$' don't match wildcards in the first field
    // MQTT v5 Spec, Section 4.7.2:
    // https://docs.oasis-open.org/mqtt/mqtt/v5.0/os/mqtt-v5.0-os.html#_Toc3901246

    if (is_wildcard(fields[0]) && nt > 0 && topic_fields[0].size() > 0 &&
        topic_fields[0][0] == '$') {
        return false;
    }

    for (size_t i = 0; i < n; ++i) {
        if (fields[i] == "#") {
            break;
        }
        if (i == nt && i < n - 1) {
            return fields[i + 1] == "#";
        }
        if (fields[i] != "+" && fields[i] != topic_fields[i]) {
            return false;
        }
    }

    return true;
}

string topic_filter::to_string() const
{
    if (const string* pval = std::get_if<string>(&filter_)) {
        return *pval;
    }

    auto fields = std::get<std::vector<string>>(filter_);
    auto n = fields.size();

    string s;
    if (n > 0) {
        for (size_t i = 0; i < n - 1; ++i) {
            s.append(fields[i]);
            s.push_back('/');
        }
        s.append(fields.back());
    }
    return s;
}

/////////////////////////////////////////////////////////////////////////////
//  						Topic Validation
/////////////////////////////////////////////////////////////////////////////

// Checks the parts of a topic name or filter that apply to both: the C
// library passes them on as NUL-terminated strings and writes their length
// into a 16-bit field without checking it.
static void validate_topic_str(const string& topic, ReasonCode rc, const char* what)
{
    if (topic.find('\0') != string::npos) {
        throw exception(
            MQTTASYNC_TOPICNAME_TRUNCATED, rc, string{what} + " contains a NUL character"
        );
    }
    if (topic.length() > MAX_TOPIC_LEN) {
        throw exception(MQTTASYNC_FAILURE, rc, string{what} + " is longer than 65535 bytes");
    }
}

void validate_topic_name(const string& topic)
{
    const auto rc = ReasonCode::TOPIC_NAME_INVALID;

    validate_topic_str(topic, rc, "Topic name");

    if (topic.empty())
        throw exception(MQTTASYNC_FAILURE, rc, "Topic name is empty");

    if (topic.find_first_of("+#") != string::npos)
        throw exception(MQTTASYNC_FAILURE, rc, "Topic name contains a wildcard");
}

void validate_topic_filter(const string& filter)
{
    validate_topic_str(filter, ReasonCode::TOPIC_FILTER_INVALID, "Topic filter");
}

void validate_topic_filters(const string_collection& filters)
{
    for (size_t i = 0; i < filters.size(); ++i) validate_topic_filter(filters[i]);
}

/////////////////////////////////////////////////////////////////////////////
}  // namespace mqtt
