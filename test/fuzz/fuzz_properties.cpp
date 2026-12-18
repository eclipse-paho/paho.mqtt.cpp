// fuzz_properties.cpp
//
// libFuzzer target for the MQTT v5 property classes.
//

/*******************************************************************************
 * Copyright (c) 2026 Roman Ondráček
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
 * AI Disclosure: This file was partly AI-generated. The AI-generated
 * portions are made available under CC0-1.0 and not subject to the
 * project's licence. The human contributor has reviewed and verified
 * that the code is correct.
 *
 * SPDX-License-Identifier: EPL-2.0 and CC0-1.0
 *
 * Contributors:
 *    Roman Ondráček - initial implementation
 *******************************************************************************/

// The input is a serialized property list, as it is received from a server: a
// variable byte integer length followed by the properties. A list which Paho C's
// MQTTProperties_read() accepts is wrapped in an mqtt::properties, as the client
// does with the properties of the packets it receives, and the copies, the value
// getters and the property constructors are checked against it. The properties
// are also serialized with MQTTProperties_write() into a buffer of
// MQTTProperties_len() bytes, as the library does when it sends them.

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <string>

#include "mqtt/properties.h"

using namespace mqtt;

static bool same_data(const MQTTLenString& a, const MQTTLenString& b)
{
    return a.len == b.len && (a.len == 0 || std::memcmp(a.data, b.data, size_t(a.len)) == 0);
}

static bool same_property(const MQTTProperty& a, const MQTTProperty& b)
{
    if (a.identifier != b.identifier)
        return false;

    switch (::MQTTProperty_getType(a.identifier)) {
        case MQTTPROPERTY_TYPE_BYTE:
            return a.value.byte == b.value.byte;
        case MQTTPROPERTY_TYPE_TWO_BYTE_INTEGER:
            return a.value.integer2 == b.value.integer2;
        case MQTTPROPERTY_TYPE_FOUR_BYTE_INTEGER:
        case MQTTPROPERTY_TYPE_VARIABLE_BYTE_INTEGER:
            return a.value.integer4 == b.value.integer4;
        case MQTTPROPERTY_TYPE_UTF_8_STRING_PAIR:
            return same_data(a.value.data, b.value.data) && same_data(a.value.value, b.value.value);
        case MQTTPROPERTY_TYPE_BINARY_DATA:
        case MQTTPROPERTY_TYPE_UTF_8_ENCODED_STRING:
            return same_data(a.value.data, b.value.data);
    }
    return false;
}

static void check_same(const properties& props, const MQTTProperties& cprops)
{
    if (props.size() != size_t(cprops.count))
        abort();
    for (size_t i = 0; i < props.size(); ++i) {
        if (!same_property(props[i].c_struct(), cprops.array[i]))
            abort();
    }
}

// A property made with the public constructors from the value of prop
static property rebuild(const property& prop)
{
    auto code = prop.type();

    switch (::MQTTProperty_getType(MQTTPropertyCodes(code))) {
        case MQTTPROPERTY_TYPE_BYTE:
            return property(code, int32_t(get<uint8_t>(prop)));
        case MQTTPROPERTY_TYPE_TWO_BYTE_INTEGER:
            return property(code, int32_t(get<uint16_t>(prop)));
        case MQTTPROPERTY_TYPE_FOUR_BYTE_INTEGER:
        case MQTTPROPERTY_TYPE_VARIABLE_BYTE_INTEGER:
            return property(code, get<uint32_t>(prop));
        case MQTTPROPERTY_TYPE_UTF_8_STRING_PAIR: {
            auto [name, value] = get<string_pair>(prop);
            return property(code, string_ref(name), string_ref(value));
        }
        default:
            return property(code, string_ref(get<string>(prop)));
    }
}

static void serialize(const MQTTProperties& cprops)
{
    int len = ::MQTTProperties_len(const_cast<MQTTProperties*>(&cprops));
    char* buf = static_cast<char*>(malloc(size_t(len)));

    if (buf) {
        char* ptr = buf;
        ::MQTTProperties_write(&ptr, const_cast<MQTTProperties*>(&cprops));
        if (ptr != buf + len)
            abort();
        free(buf);
    }
}

// Paho C up to v1.3.16 can read up to two 64 KiB strings past the end of a truncated
// property list (eclipse-paho/paho.mqtt.c#1703). The list is followed by this much
// padding, so that those reads stay in the buffer: reading the list is fuzzed in Paho C
// itself, and this target is for the C++ classes.
static constexpr size_t PADDING = 2 * (65535 + 3) + 16;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    MQTTProperties cprops = MQTTProperties_initializer;
    char* buf = static_cast<char*>(calloc(size + PADDING, 1));
    char* ptr = buf;

    if (buf == nullptr)
        return 0;
    std::memcpy(buf, data, size);

    if (::MQTTProperties_read(&cprops, &ptr, buf + size) == 1) {
        properties props(cprops);
        check_same(props, cprops);

        properties copy(props);
        check_same(copy, cprops);
        properties moved(std::move(copy));
        check_same(moved, cprops);
        properties assigned;
        assigned = moved;
        check_same(assigned, cprops);

        properties rebuilt;
        std::ostringstream os;
        for (const auto& prop : props) {
            property p(prop);
            property q(std::move(p));
            p = q;
            if (!same_property(p.c_struct(), q.c_struct()))
                abort();

            auto r = rebuild(prop);
            if (!same_property(r.c_struct(), prop.c_struct()))
                abort();
            rebuilt.add(r);

            if (!props.contains(prop.type()) || props.count(prop.type()) == 0)
                abort();
            os << prop << prop.type_name();
        }
        check_same(rebuilt, cprops);

        serialize(props.c_struct());
        serialize(rebuilt.c_struct());

        ::MQTTProperties_free(&cprops);
    }

    free(buf);
    return 0;
}
