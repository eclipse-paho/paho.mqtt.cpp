// test_topic_matcher.cpp
//
// Unit tests for the topic_matcher class in the Paho MQTT C++ library.
//

/*******************************************************************************
 * Copyright (c) 2022 Frank Pagliughi <fpagliughi@mindspring.com>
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
 *******************************************************************************/

#define UNIT_TESTS

#include <memory>
#include <set>
#include <string>

#include "catch2_version.h"
#include "mqtt/topic_matcher.h"

using namespace mqtt;

// Gets the set of filters in the collection that match the topic.
template <typename T>
static std::set<std::string> matching_filters(topic_matcher<T>& tm, const std::string& topic)
{
    std::set<std::string> filters;
    for (auto it = tm.matches(topic); it != tm.matches_end(); ++it) filters.insert(it->first);
    return filters;
}

using filter_set = std::set<std::string>;

/////////////////////////////////////////////////////////////////////////////

TEST_CASE("insert/get", "[topic_matcher]")
{
    topic_matcher<int> tm;

    tm.insert({"some/random/topic", 42});

    auto it = tm.find("some/random/topic");

    REQUIRE(it != tm.end());
    REQUIRE(it->first == "some/random/topic");
    REQUIRE(it->second == 42);
}

TEST_CASE("matcher initialize", "[topic_matcher]")
{
    topic_matcher<int> tm{
        {"some/random/topic", 42},
        {"some/#", 99},
        {"some/other/topic", 55},
        {"some/+/topic", 33}
    };

    auto it = tm.matches("some/random/topic");

    for (; it != tm.matches_end(); ++it) {
        bool ok =
            ((it->first == "some/random/topic" && it->second == 42) ||
             (it->first == "some/#" && it->second == 99) ||
             (it->first == "some/+/topic" && it->second == 33));
        REQUIRE(ok);
    }
}

// This one is mostly borrowed from the Paho Python tests.
// It has a number of good corner cases that shoud and should not match.
TEST_CASE("matcher matches", "[topic_matcher]")
{
    // Should match

    REQUIRE((topic_matcher<int>{{"foo/bar", 42}}.has_match("foo/bar")));
    REQUIRE((topic_matcher<int>{{"foo/+", 42}}.has_match("foo/bar")));
    REQUIRE((topic_matcher<int>{{"foo/+/baz", 42}}.has_match("foo/bar/baz")));
    REQUIRE((topic_matcher<int>{{"foo/+/#", 42}}.has_match("foo/bar/baz")));
    REQUIRE((topic_matcher<int>{{"foo/bar/#", 42}}.has_match("foo/bar/baz")));
    REQUIRE((topic_matcher<int>{{"foo/bar/#", 42}}.has_match("foo/bar")));
    REQUIRE((topic_matcher<int>{{"A/B/+/#", 42}}.has_match("A/B/B/C")));
    REQUIRE((topic_matcher<int>{{"#", 42}}.has_match("foo/bar/baz")));
    REQUIRE((topic_matcher<int>{{"#", 42}}.has_match("/foo/bar")));
    REQUIRE((topic_matcher<int>{{"/#", 42}}.has_match("/foo/bar")));
    REQUIRE((topic_matcher<int>{{"$SYS/bar", 42}}.has_match("$SYS/bar")));
    REQUIRE((topic_matcher<int>{{"foo/#", 42}}.has_match("foo/$bar")));
    REQUIRE((topic_matcher<int>{{"foo/+/baz", 42}}.has_match("foo/$bar/baz")));

    // Should not match

    REQUIRE(!(topic_matcher<int>{{"test/6/#", 42}}.has_match("test/3")));
    REQUIRE(!(topic_matcher<int>{{"foo/bar", 42}}.has_match("foo")));
    REQUIRE(!(topic_matcher<int>{{"foo/+", 42}}.has_match("foo/bar/baz")));
    REQUIRE(!(topic_matcher<int>{{"foo/+/baz", 42}}.has_match("foo/bar/bar")));
    REQUIRE(!(topic_matcher<int>{{"foo/+/#", 42}}.has_match("fo2/bar/baz")));
    REQUIRE(!(topic_matcher<int>{{"/#", 42}}.has_match("foo/bar")));
    REQUIRE(!(topic_matcher<int>{{"#", 42}}.has_match("$SYS/bar")));
    REQUIRE(!(topic_matcher<int>{{"$BOB/bar", 42}}.has_match("$SYS/bar")));
    REQUIRE(!(topic_matcher<int>{{"+/bar", 42}}.has_match("$SYS/bar")));
}

// Every matching filter must be found, including a '#' filter that matches
// the parent level of a topic that also has its own filter.

TEST_CASE("matcher finds all matches", "[topic_matcher]")
{
    SECTION("parent and multi-level wildcard")
    {
        topic_matcher<int> tm{{"a", 1}, {"a/#", 2}};
        REQUIRE(matching_filters(tm, "a") == filter_set{"a", "a/#"});
        REQUIRE(matching_filters(tm, "a/b") == filter_set{"a/#"});
    }

    SECTION("deeper parent and multi-level wildcard")
    {
        topic_matcher<int> tm{{"a/b", 1}, {"a/b/#", 2}, {"a/+", 3}, {"#", 4}};
        REQUIRE(matching_filters(tm, "a/b") == filter_set{"a/b", "a/b/#", "a/+", "#"});
    }

    SECTION("all wildcard types")
    {
        topic_matcher<int> tm{
            {"some/random/topic", 1}, {"some/#", 2},      {"some/+/topic", 3},
            {"+/random/+", 4},        {"#", 5},           {"some/random/topic/#", 6},
            {"other/#", 7},           {"some/random", 8}, {"some/+", 9}
        };
        REQUIRE(
            matching_filters(tm, "some/random/topic") == filter_set{
                                                             "some/random/topic", "some/#",
                                                             "some/+/topic", "+/random/+",
                                                             "#", "some/random/topic/#"
                                                         }
        );
    }

    SECTION("'$' topics with a parent match")
    {
        topic_matcher<int> tm{{"$SYS", 1}, {"$SYS/#", 2}, {"#", 3}, {"+", 4}};
        REQUIRE(matching_filters(tm, "$SYS") == filter_set{"$SYS", "$SYS/#"});
    }
}

// Removing a filter leaves an empty node in the collection until it is
// pruned. That must not stop the search for other matches.

TEST_CASE("matcher remove", "[topic_matcher]")
{
    SECTION("removed multi-level wildcard")
    {
        topic_matcher<int> tm{{"a/+", 1}, {"a/#", 2}};
        auto val = tm.remove("a/#");
        REQUIRE(val);
        REQUIRE(*val == 2);

        REQUIRE(tm.has_match("a/x"));
        REQUIRE(matching_filters(tm, "a/x") == filter_set{"a/+"});
        REQUIRE(matching_filters(tm, "a") == filter_set{});
    }

    SECTION("removed deeper multi-level wildcard")
    {
        topic_matcher<int> tm{{"a/b/+", 1}, {"a/b/#", 2}};
        tm.remove("a/b/#");
        REQUIRE(matching_filters(tm, "a/b/c") == filter_set{"a/b/+"});
    }

    SECTION("removed exact filter")
    {
        topic_matcher<int> tm{{"a/b", 1}, {"a/+", 2}, {"#", 3}};
        tm.remove("a/b");
        REQUIRE(matching_filters(tm, "a/b") == filter_set{"a/+", "#"});
    }

    SECTION("removed then pruned")
    {
        topic_matcher<int> tm{{"a/+", 1}, {"a/#", 2}};
        tm.remove("a/#");
        tm.prune();
        REQUIRE(matching_filters(tm, "a/x") == filter_set{"a/+"});
    }

    SECTION("remove missing filter")
    {
        topic_matcher<int> tm{{"a/b", 1}};
        REQUIRE(!tm.remove("a/c"));
        REQUIRE(!tm.remove("a"));
    }

    SECTION("move-only values")
    {
        topic_matcher<std::unique_ptr<int>> tm;
        tm.insert({"a/b", std::make_unique<int>(42)});

        auto val = tm.remove("a/b");
        REQUIRE(val);
        REQUIRE(*val);
        REQUIRE(**val == 42);
        REQUIRE(!tm.has_match("a/b"));
    }
}

TEST_CASE("matcher empty", "[topic_matcher]")
{
    topic_matcher<int> tm;
    REQUIRE(tm.empty());

    tm.insert({"a/b", 1});
    REQUIRE(!tm.empty());

    // Empty once the only value is removed, with or without pruning
    tm.remove("a/b");
    REQUIRE(tm.empty());

    tm.prune();
    REQUIRE(tm.empty());

    const topic_matcher<int> ctm{{"x", 1}};
    REQUIRE(!ctm.empty());
}
