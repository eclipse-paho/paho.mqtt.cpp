// fuzz_topic_matcher.cpp
//
// libFuzzer target for the topic_matcher and topic_filter classes.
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

// The input is a list of commands, one per line:
//   +<filter>  inserts the filter into the matcher
//   -<filter>  removes it
//   p          prunes the matcher
//   ?<topic>   checks the matches of the topic
// The matches the topic_matcher finds for a topic are compared with the filters
// for which topic_filter::matches() is true. Filters and topics which aren't valid
// MQTT topic filters and names are skipped.

#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

#include "mqtt/topic.h"
#include "mqtt/topic_matcher.h"

static bool valid_topic(const std::string& topic)
{
    return !topic.empty() && topic.find_first_of("+#") == std::string::npos;
}

// '+' and '#' must be whole levels, and '#' only the last one (MQTT v5 4.7.1)
static bool valid_filter(const std::string& filter)
{
    if (filter.empty())
        return false;

    auto fields = mqtt::topic::split(filter);
    for (size_t i = 0; i < fields.size(); ++i) {
        const auto& field = fields[i];
        if (field.find_first_of("+#") != std::string::npos && field != "+" &&
            !(field == "#" && i == fields.size() - 1))
            return false;
    }
    return true;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
    std::string input(reinterpret_cast<const char*>(data), size);
    mqtt::topic_matcher<int> matcher;
    std::map<std::string, int> filters;
    int next_id = 0;
    size_t pos = 0;

    while (pos < input.size()) {
        auto eol = input.find('\n', pos);
        if (eol == std::string::npos)
            eol = input.size();
        auto line = input.substr(pos, eol - pos);
        pos = eol + 1;

        if (line.empty())
            continue;

        auto arg = line.substr(1);
        switch (line[0]) {
            case '+':
                if (valid_filter(arg)) {
                    matcher.insert({arg, next_id});
                    filters[arg] = next_id++;
                    if (mqtt::topic_filter(arg).to_string() != arg)
                        abort();
                }
                break;

            case '-':
                matcher.remove(arg);
                filters.erase(arg);
                break;

            case 'p':
                matcher.prune();
                break;

            case '?':
                if (valid_topic(arg)) {
                    std::set<int> found, expected;

                    for (auto it = matcher.matches(arg); it != matcher.matches_end(); ++it) {
                        if (!found.insert(it->second).second)
                            abort();  // the same filter matched twice
                    }

                    for (const auto& filter : filters) {
                        if (mqtt::topic_filter(filter.first).matches(arg))
                            expected.insert(filter.second);
                    }

                    if (found != expected || matcher.has_match(arg) != !expected.empty())
                        abort();
                }
                break;
        }
    }

    if (matcher.empty() != filters.empty())
        abort();

    return 0;
}
