# Change Log
#
# Eclipse Paho MQTT C++ Library

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

# [Version 1.7.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.6.0..v1.7.0) (2026-12-18)

Behavior changes to be aware of when upgrading (details are in the list below):

- The synchronous `client::connect()` no longer starts the consumer queue if a callback is set. An application that uses both must call `start_consuming()` itself.
- The listener passed to `connect()` is no longer called again on each automatic reconnect. Use `callback::connected()` or `set_connected_handler()`.
- `reconnect()` returns a new token, and throws if the client is already connected.
- `connect()` throws if the client is already connected, or if another connect is in progress.
- The update connection handler is now also called by `reconnect()`, and can change the user name and password for it.
- Invalid topics and topic filters, and fields too long for the protocol, now throw an `mqtt::exception`.
- Paho C v1.3.17 or later is now required.
- `connection_lost()` is now called when an MQTT v5 server sends a DISCONNECT, but only if the application uses neither a disconnected handler nor the consumer queue. Those still get a 'disconnected' notification, and no 'connection lost', as before.
- If the MQTT version is set in the `create_options`, it's now also used to connect when the `connect_options` don't have a version. Before, that connected with v3.1.1.
- To publish before calling `connect()`, the MQTT version must be set in the `create_options`, and the client can then only connect with that version.

All changes:

- Bumped the Paho C submodule to v1.3.17, and raised the minimum version required by the CMake build from v1.3.14 to v1.3.17. Among the [fixes in the C library](https://github.com/eclipse-paho/paho.mqtt.c/releases/tag/v1.3.17):
    - `callback::connection_lost()` and the connection lost handler are now called when an MQTT v5 server sends a DISCONNECT, such as when another client takes over the session ([C #1619](https://github.com/eclipse-paho/paho.mqtt.c/issues/1619)). Before, an application using only those wasn't told that it was disconnected. They are not called if the disconnect was already reported to a disconnected handler or the consumer queue.
    - Fixed a double free of a QoS 1 or 2 message payload when sending it failed with a socket error.
- [#395](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/395), [PR #580](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/580) Fixed a use-after-free of WebSocket HTTP headers in copies of `connect_options`. A copied or moved object (including the result of `connect_options_builder::finalize()` and the copy made by `async_client::connect()`) kept pointing at the original object's header array, which the C library then read on every connect and reconnect.
- [#576](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/576), [PR #573](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/573), [PR #581](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/581) Fixed memory leaks and use of uninitialized memory in `mqtt::property`. The copy and move assignment operators now free the memory the property already owns, so iterating over a `properties` collection no longer leaks on every element. The default-constructed property held by every `properties::const_iterator` is now zero-initialized, so destroying or copying an iterator that was never dereferenced no longer frees or copies garbage pointers.
- Fixed a use-after-free when restarting the consumer. `async_client::start_consuming()` destroyed and replaced a closed consumer queue while a consumer thread, or a C library callback, could still be using it. The queue is now created once and reused: it is cleared and reopened on restart. The C library callbacks also read the queue pointer under the client's lock.
- Added `thread_queue::reopen()` to reopen a closed queue.
- Fixed a thread waiting on a `thread_queue` that missed the close if the queue was reopened before the thread woke up, so it kept waiting. With the consumer queue, a thread blocked in `consume_event()` or `consume_message()` could miss the shutdown when consuming was stopped and quickly restarted.
- [#585](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/585) Fixed a data race in the token getters. `get_message_id()`, `is_complete()`, `get_return_code()`, `get_reason_code()` and `get_error_message()` read the token's state without its lock, while the completion callbacks wrote it from the library thread. This affected, for example, polling `is_complete()`, or calling `get_pending_delivery_tokens()` while acknowledgements were arriving. `set_action_callback()` also read the return code after releasing the lock.
- [#574](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/574) Fixed the dead EPL v2.0 link in the LICENSE file, and the EDL v1.0 link in notice.html, which went to the general Eclipse legal page. All license links now use the current HTTPS addresses.
- Fixed `event::is_shutdown()`, which tested for a `disconnected_event` instead of a `shutdown_event`. It returned `false` for the event produced when the consumer queue is closed, and `true` for a DISCONNECT from the server.
- Fixed `async_client::try_consume_message_until()` (and the sync `client` version), which had its disconnect test inverted. It returned `true` with an empty message for a 'connected' event, and skipped over disconnect and shutdown events.
- Fixed `topic_matcher` searches that missed matching filters:
    - A multi-level wildcard filter was not found for its parent level when the parent also had a filter. For example, with filters "a" and "a/#", the topic "a" only matched "a".
    - A search stopped early when it reached a filter that had been removed (but not pruned). For example, with filters "a/+" and "a/#", after removing "a/#", the topic "a/x" matched nothing.
- Fixed `topic_matcher::empty()`, which did not compile. It now also reports a collection as empty when all its filters were removed, even if it has not been pruned.
- `topic_matcher::remove()` now moves the value out of the collection, rather than copying it, so it works with move-only types.
- `to_string(ReasonCode)` and `operator<<(std::ostream&, ReasonCode)` no longer crash on a reason code that the C library doesn't recognize, such as a non-standard code from a server. They return "Unknown reason code (0x..)" instead.
- Fixed a buffer over-read of the TLS ALPN protocol list. The wire-format buffer passed to the C library is now NUL-terminated. `ssl_options::set_alpn_protos()` now throws an `mqtt::exception` for a protocol name that is empty, longer than 255 bytes, or contains a NUL.
- Topics are now validated before they are passed to the C library, which writes their length as 16 bits and treats them as NUL-terminated strings. These throw an `mqtt::exception`:
    - Publishing to a topic that contains a NUL character (`MQTTASYNC_TOPICNAME_TRUNCATED`), which was silently truncated and published to a different topic.
    - Publishing to a topic that is longer than 65535 bytes, contains a wildcard ('+' or '#'), or is empty without a Topic Alias property. The reason code in the exception is `TOPIC_NAME_INVALID`.
    - Subscribing or unsubscribing with a topic filter that contains a NUL or is longer than 65535 bytes. The reason code is `TOPIC_FILTER_INVALID`.
- Added public topic validation functions in `topic.h`: `validate_topic_name()`, `validate_topic_filter()` and `validate_topic_filters()`, along with `MAX_TOPIC_LEN`. Added `message::validate_topic()`, which also allows an empty topic when the message has a Topic Alias. These are the checks the client now applies before publishing, subscribing and unsubscribing.
- Fields that would be sent with a truncated length now throw an `mqtt::exception`: a message payload of 2 GiB or more; a user name, password, will topic or will payload longer than 65535 bytes; and a v5 string or binary property longer than 65535 bytes. A will topic that contains a NUL character is also rejected.
- Passwords are cleared from memory when they are no longer used. `connect_options` and `connect_data` keep a private copy of the password, shared by their copies, which is zeroed when the last of them is destroyed. `ssl_options` zeroes the private key password when it is destroyed or replaced.
- Restored the definition of the `connect_data` default constructor, which was declared but missing since v1.5.0, so code using it failed to link.
- Documented that TLS hostname verification is off by default, and that it should be turned on with `ssl_options::set_verify(true)` or `ssl_options_builder::verify()` for most applications. The `ssl_publish` example now turns it on. The default is expected to change in a future major release.
- Fixed unbounded memory growth in the synchronous `client` when a callback is set. `client::connect()` always started the consumer queue, so every incoming message was delivered to the callback *and* kept in the queue, which nothing read. Now `connect()` only starts the queue if no callback was set. An application that uses a callback and also reads messages with `consume_message()` must now call `start_consuming()` itself.
- [#465](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/465), [#521](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/521), [#551](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/551) Fixed `reconnect()`:
    - A failed reconnect never completed its token, so `wait()` blocked forever, the listener's `on_failure()` was never called, and the sync `client::reconnect()` threw `timeout_error` instead of the real error. The C library's reconnect function can't report a failure, so `reconnect()` now starts a new connect with the previous options.
    - `reconnect()` now returns a new token, which keeps the listener and user context of the previous connect token. Its `get_connect_response()` returns the response from the new connection, rather than the previous one.
    - `reconnect()` works after a manual `disconnect()`, including when automatic reconnect is enabled.
    - `reconnect()` now throws if the client is already connected. Before, it returned a token that never completed.
    - `reconnect()` now calls the update connection handler, so it can supply new credentials, such as a fresh token for the password. In v1.6.0, `reconnect()` only called it when automatic reconnect was on. The new user name and password are kept for later reconnects, and returned by `get_connect_options()`.
- `connect()` now throws if the client is already connected. Before, it returned a token that never completed, since the C library ignores the request.
- Fixed a `connect()` made while another connect was in progress. The C library rejects it, and `connect()` threw, but the client had already replaced its connect token and options. The first connect still completed, but a later `reconnect()` threw "Can't reconnect before a successful connect", and the options with the WebSocket HTTP headers that the first connect was still using were freed. The client is now left as it was.
- The disconnected handler is now called after the connection is closed, rather than just before. The client no longer reports that it's still connected, and `reconnect()` can be called from the handler, such as to decide based on the reason code.
    - Known limitation: when the client was given more than one server URI, a reconnect started from a disconnected or connection lost handler is reported to the token's listener as a failure, and then as a success when it connects. The C library tries the next server itself after calling the handler, and it rejects that attempt as a duplicate of the application's, which fails the application's token. Use automatic reconnect in that case.
- [#356](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/356) Calling `set_callback()` while a connection is being made no longer removes the previous callback when it fails, in both the async and sync clients. The sync `client` used to keep the rejected callback. The deadlock in that issue was fixed in v1.5.0, and now has a unit test.
- [#579](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/579), [PR #582](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/582) Fixed the connect listener being called twice for each successful connect. The C library completes the connect token, and the client's "connected" callback completed it again whenever a callback, connected handler or consumer was set. The token is now only completed there if it isn't already. As a result, the listener of the original `connect()` is no longer called again on each automatic reconnect; use `callback::connected()` or `set_connected_handler()` to be notified of those.
- Fixed publishing messages before calling `connect()`, with a client created to allow it with `send_while_disconnected(true, true)`:
    - With persistence and a v3 connection, the messages were never removed from persistence, so they were sent again each time that the application restarted.
    - If the client was created for v3, `publish()` failed with "Options for wrong MQTT version".
    - The MQTT version must now be set in the `create_options`, or `publish()` throws an exception with the code `MQTTASYNC_WRONG_MQTT_VERSION`. The client can then only connect with that version, and `connect()` throws the same error for any other. This isn't required to publish after calling `connect()`, even if the connection isn't complete.
- Fixed a v5 `connect()` that sent the Session Expiry Interval twice, a protocol error that the server rejects, when the version came from the `create_options`, the session wasn't started clean, and the application had already added that property to the connect options.
- Fixed setting handlers while connecting or disconnecting. `set_connection_lost_handler()`, `set_disconnected_handler()`, `set_message_callback()` and `set_update_connection_handler()` threw when the C library rejected the request, but kept the new handler anyway, and lost the previous one. Now the previous handler is kept. `set_connected_handler()` no longer calls the C library, so it can be called at any time.
- Fixed data races between the application and the C library threads. The handlers, and the connect token and options, are now read and replaced under the client's lock. This includes setting a connected or connection lost handler while a connection completes, and a `reconnect()` while an automatic reconnect completes.
- The MQTT version no longer needs to be set in both the `create_options` and `connect_options`. If it's only in the `create_options`, `connect()` uses that. For v5, the clean session setting is converted to the equivalent clean start and session expiry.
- Added `create_options::is_mqtt_version_set()`.
- Fixed QoS 1 and 2 publishes that never completed with a user-defined persistence class whose `remove()` throws an exception if the key doesn't exist, such as the one in the `sync_publish` example. The C library routinely removes keys that don't exist, so that is no longer reported to it as an error.
- Fixed the `connect_options` and `connect_options_builder` constructors, which ignored a version of `MQTTVERSION_3_1` or `MQTTVERSION_3_1_1`, and used the default.
- A successful completion of a token now clears any reason code and error message left from an earlier failure, so a token can no longer report success to its listener and then throw from `wait()`.
- The event consume functions, `consume_event()`, `try_consume_event()`, and the event-returning `try_consume_event_for()` and `try_consume_event_until()`, now throw "Consumer not started" if consuming wasn't started, instead of dereferencing a null queue.
- Added the missing definition of the `connect_data` copy constructor.
- Fixed doxygen warnings for missing params, etc, and for obsolete tags as of Doxygen v1.9.8
- [#543](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/543) Fixed building the unit tests with shared libraries (DLLs) on Windows with CMake v3.21 to v3.25. The step added in v1.6.0 to copy the DLLs next to the test executable used an option that requires CMake v3.26.
- [#566](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/566) Fixed the CMake error "export called with target ... that is not in any export set" when a parent project builds both this library and the Paho C library, such as with `FetchContent`, and `PAHO_WITH_MQTT_C` is off. In that case the targets are only exported by the install, and not from the build tree.
- [#570](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/570) Added PAHO_ENABLE_CPACK option for CMake to allow users to disable CPack configuration
- Updated the GitHub Actions CI to build on macOS and to use Catch2 v3

# [Version 1.6.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.5.3..v1.6.0) (2026-02-24)

- Bumped Paho C submodule to v1.3.16 and updated directory name to externals/paho.mqtt.c
    - Some significant performance increases (lower latency) for connect and publish
- Fixed `topic_matcher` and `topic_filter` to properly match parent with multi-level ('#') wildcard.
- Slight optimization of `topic_filter` to do simple string comparison if the filter does not contain wildcards.
- [#80](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/80) Set a minimum version for Paho C in the CMake file. Report the version found.
- [#360](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/360) .deb version properly set, and add architecture name to .deb file
- [#555](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/555) remove const from connect_options_builder 'move' constructor
- [#556](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/556) fix potential deadlock in `thread_queue` on capacity increase.
- [#557](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/557) Incorrect default retain value in a will options constructor
- [#559](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/559) prevent undefined behaviour on empty topic matching
- [#571](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/571) Sync reconnect example crashes on first reconnect


# [Version 1.5.3](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.5.2..v1.5.3) (2025-05-15)

- Fix the bundled Paho C build foc C23 compilers by forcing C99 compliance in CMake build
- [#544](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/544) and [#550](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/550) Use std::vector<unsigned char> for the ALPN protocol list in wire format
- [#547](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/547) Fixed up some of the v5 examples for proper connect options
- [#549](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/549) Update TEST_EXTERNAL_SERVER urls


## [Version 1.5.2](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.5.1..v1.5.2) (2025-03-11)

- Fixed the Version number and string.
- Synchronous `Client` constructors updated to use `persistence_type` and (just) `create_options`
    - Restored compatibility with `async_client`
- [#505](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/505): Example of retrieving MQTT v5 properties in message received callback
- [#537](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/537) Fixed the Windows DLL build by exporting message::EMPTY_STR and message::EMPTY_BIN
- [#540](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/537) Missing default argument in `async_client` changed constructor breaks code compatibility


## [Version 1.5.1](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.5.0..v1.5.1) - (2025-02-09)

- Minor fixes to README and docs
- [#532](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/532) Fix CMake install target lib path
- [#534](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/534) Fixed seg fault with clang in get_topic() when publishing a message
- [#535](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/535) Fixed last few files that were not properly licenced for EPL v2.0


## [Version 1.5.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.4.1..v1.5.0) - (2025-01-07)

- Code base updated to to C++17
    - Now a C++17 compiler is required to compile the library
- CMake minimum required version raised to v3.13
    - Need a fairly recent CMake for C++17 support (>= v3.12)
    - [#504](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/504) CMake v3.13 allows INSTALL(TARGETS) to work outside the current directory.
- Clients always created for v5 persistence format, making it universal for any connection.
    - If the application specifies a version it is kept as a hint for default connections.
    - The version for the connection should be specified in the connect options.
- The `create_options` now have all the parameters to create a client.
    - Can specify Server URL, Client ID, and persistence in the create options.
    - New client constructor that takes just the options object
    - The client caches a const `create_options` struct with all the creation parameters
    - Client creation internally simplified without breaking the public API
- Expanded the message constmer to be a full client "event" consumer.
    - The events are for *connected, connection_lost, disconnected, message arrived,* and application *shutdown.*
    - The application can get client state change notifications without resorting to callbacks.
- There's a new `persistence_type` (std::variant) that can hold any of the persistence specifiers (none, file directory, or user interface).
- Most of the class static constants are now `constexpr`.
- Removed the fake `ReasonCode::MQTTPP_V3_CODE`. Now all reason codes in a v3 connection are SUCCESS.
- The `mqtt::exception` checks if the 'rc' return code actually contains a reason code error, amd if so, sets it as the reason code.
- `property` can now report the `typeid` of its contained value.
- The `properties` list implements a const iterator
- Added a `to_string()` and `operator<<()` for reason codes.
- `thread_queue` is now closable.
- Added documentation for UNIX domain sockets coming in with Paho C v1.3.14
- Removed the manual implementation of `make_unique<>()`
- Added `create_options` assignment operators.
- Fixed some corner cases for topic_filter::matches()
- Cleaned up and fixed a number of example apps.
    - Most apps now except a server URI from the command line
    - 'data_publish' example uses C++17 std::filesystem for creating a file-based encrypted persistence for messages.
- Updated local CI (buildtst.sh) for current compilers and unit tests.
- Reorganized the source repository
- Completely reformat the sources and added a .clang-format file (a project master and a slightly-different one for headers).
- Added GitHub CI Action, removing legacy Travis and Appveyor files
- [#410](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/410) Added 'shutdown_event' to the event consumer and reworked consumer to prevent propagating exceptions on shutdown.
- [#451](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/451) Added low keep alive to async_publish_time to test connected/connection_lost callbacks
- [#503](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/503) Fixed issue that generated docs were empty.
- [#518](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/518) Add function for checking async consumer event queue size
- [#519](https://github.com/eclipse-paho/paho.mqtt.cpp/pull/519) Fix potential deadlock in set_callback
- [#524](https://github.com/eclipse-paho/paho.mqtt.cpp/issues/524) Fixed copy and move operations for 'subscribe_options'. Added unit tests.


## [Version 1.4.1](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.4.0..v1.4.1) - (2024-07-09)

- [#458](https://github.com/eclipse/paho.mqtt.cpp/issues/458) Set 'disconnected' handler for the consumer queue.


## [Version 1.4.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.3.2..v1.4.0) - (2024-06-16)

- Ability to build the Paho C library automatically (now working properly)
    - CMake 'PAHO_WITH_MQTT_C' option properly compiles the existing Paho C v1.3.13
    - Moved 'src/externals/' to top-level
- Reorganized the source tree:
    - Moved header files to top-level 'include/' directory.
    - Moved 'src/sampless/' to top-level and renamed 'examples/'
- Fixed and optimized 'topic_matcher' trie collection
- Added some missing Eclipse/Paho legal documents to the repo.
- Ran a spell-checker over the code and doc files.

- [#498](https://github.com/eclipse/paho.mqtt.cpp/issues/498) Overloaded property constructor to also take a uint32_t
- [#491](https://github.com/eclipse/paho.mqtt.cpp/pull/491) add topic_matcher.h to install
- [#485](https://github.com/eclipse/paho.mqtt.cpp/pull/485) export dependencies
- [#484](https://github.com/eclipse/paho.mqtt.cpp/pull/484) add token::get_message
- [#480](https://github.com/eclipse/paho.mqtt.cpp/issues/480) Fixed Paho C version in 'install_paho_mqtt_c.sh' script.
- [#473](https://github.com/eclipse/paho.mqtt.cpp/issues/473) Getter for the client's cached connect options.
- [#466](https://github.com/eclipse/paho.mqtt.cpp/pull/466) Iterable string collection
- [#416](https://github.com/eclipse/paho.mqtt.cpp/issues/416) Removed FindPahoMqttC.cmake. Using Paho C package directly.


## [Version 1.3.2](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.3.1..v1.3.2) - (2023-12-05)

- [#463](https://github.com/eclipse/paho.mqtt.cpp/issues/463) Fixed generator expression for older CMake
- [#378](https://github.com/eclipse/paho.mqtt.cpp/issues/378) Bad LWT message in async_publish.cpp sample.


## [Version 1.3.1](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.3.0..v1.3.1) - (2023-11-23)

- [#462](https://github.com/eclipse/paho.mqtt.cpp/pull/462) Fix version string for version v1.3.x


## [Version 1.3.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.2.0..v1.3.0) - (2023-11-22)

- Fixed building and using library as DLL on Windows with MSVC
- Updated License to Eclipse Public License v2.0
- Updated create and connect options to better deal with MQTT protocol version
- Defaulting connect version to v5 if specified in create options.
- Added a `topic_filter` class to match a single filter to specific topics.
- Added a `topic_matcher` class to create a collection of items in a trie structure that can contain items tied to topic filters. (Useful for queues or callbacks per-subscription topic).
- Minor tweaks to prepare for C++20
- Support for Catch2 v3.x for unit tests (v2.x also still supported).
- Changed the sample apps to use the newer "mqtt://" schemas.
- Connect option initializers for v5 and WebSockets.

Fixed Issues and Pull Requests:

- [#343](https://github.com/eclipse/paho.mqtt.cpp/issues/343) async_client::try_consume_message_until taking single parameter fails to compile
- [#445](https://github.com/eclipse/paho.mqtt.cpp/pull/445) Update properties when moving/copying connect options.
- [#325](https://github.com/eclipse/paho.mqtt.cpp/issues/325) Cache connect options in client to keep memory valid for callbacks like SSL on_error()
- [#361](https://github.com/eclipse/paho.mqtt.cpp/issues/361) Added missing LICENSE file to conform to GitHub conventions.
- [#304](https://github.com/eclipse/paho.mqtt.cpp/issues/304) Missing create_options::DFLT_C_STRUCT symbol when linking with MSVC.
- [#429](https://github.com/eclipse/paho.mqtt.cpp/issues/429) Remove declaration of connect_options::to_string() with missing implementation.
- [#411](https://github.com/eclipse/paho.mqtt.cpp/issues/411) Missing virtual keyword for some client methods
- [#444](https://github.com/eclipse/paho.mqtt.cpp/issues/444) Unit tests to check that connect options builder sets properties.
- [#313](https://github.com/eclipse/paho.mqtt.cpp/issues/313) Get unit tests building on Windows. Needed to get rid of make_unique<> for Windows
- [#397](https://github.com/eclipse/paho.mqtt.cpp/issues/397) Doc about clean session in connect_options.h is wrong
- [#442](https://github.com/eclipse/paho.mqtt.cpp/issues/442) g++ complains with multiple definition of static constexpr for mixed C++11/17 builds
- [#445](https://github.com/eclipse/paho.mqtt.cpp/pull/445)Fix copy/move constructor for connect/disconnect opts with properties
- [#425](https://github.com/eclipse/paho.mqtt.cpp/pull/425) Silence warning for unused variable rsp in class `unsubscribe_response`
- [#440](https://github.com/eclipse/paho.mqtt.cpp/pull/440) Fix typos across the project
- [#428](https://github.com/eclipse/paho.mqtt.cpp/issues/428) Fixed type in create_options.h
- [#407](https://github.com/eclipse/paho.mqtt.cpp/pull/407) Fix nodiscard warnings in sync client
- [#385](https://github.com/eclipse/paho.mqtt.cpp/issues/385) Thread queue deadlock with multiple consumers
- [#374](https://github.com/eclipse/paho.mqtt.cpp/pull/374) Add Paho C as a submodeule
- [#350](https://github.com/eclipse/paho.mqtt.cpp/pull/350) avoid adding Paho MQTT C library twice
- [#253](https://github.com/eclipse/paho.mqtt.cpp/issues/253) implicit capture of 'this' via '[=]' is deprecated in C++20
- [#337](https://github.com/eclipse/paho.mqtt.cpp/issues/337) copy/move of caPath_ in ssl_options
- [#330](https://github.com/eclipse/paho.mqtt.cpp/pull/330) added /build/ folder to .gitignore
- [#317](https://github.com/eclipse/paho.mqtt.cpp/issues/317) String constructor using just len instead of end iterator.
- [#323](https://github.com/eclipse/paho.mqtt.cpp/issues/323) Added Session Expiry Interval to v5 chat sample to test.


## [Version 1.2.0](https://github.com/eclipse/paho.mqtt.cpp/compare/v1.1..v1.2.0) - (2020-12-27)

This release bring in some missing MQTT v5 features, brings in support for websocket headers and proxies, ALPN protocol lists, adds the builder pattern for options, and fixes a number of bugs in both the C++ library and the underlying C lib.

Requires Paho C v1.3.8

- Missing MQTT v5 features:
    - Ability to add properties to Subscribe and Unsubscribe packets (i.e. subscription identifiers)
    - "Disconnected" callback gives reason code and properties for server disconnect
- New `create_options` that can be used to construct a client with new features:
    - Send while disconnected before the 1st successful connection
    - Output buffer can delete oldest messages when full
    - Can choose to clear the persistence store on startup
    - Select whether to persist QoS 0 messages
- Started classes to create options using the Builder Pattern, with the `create_options_builder`, `connect_options_builder`, `message_ptr_builder`, etc.
- User-defined websocket HTTP headers.
- HTTP/S proxy support
- Added ALPN protocol support to SSL/TLS options
- SSL/TLS error and PSK callback support
- Update connection callback support (change credentials when using auto-reconnect)
- Updates to the sample apps:
    - Overall cleanup with better consistency
    - Example of using websockets and a proxy
    - User-based file persistence with simple encoding/encryption
    - Sharing a client between multiple threads
- Converted the unit tests to use Catch2
- All library exceptions are now properly derived from the `mqtt::exception` base class.
- [#231] Added `on_disconnected` callback to handle receipt of disconnect packet from server.
- [#211, #223, #235] Removed use of Log() function from the Paho C library.
- [#227] Fixed race condition in thread-safe queue
- [#224] & [#255] Subscribing to MQTT v3 broker with array of one topic causes segfault.
- [#282] Ability to build Debian/Ubuntu package
- [#300] Calling `reconnect()` was hanging forever, even when successful. In addition several of the synchronous `client` calls were hanging forever on failure. They now properly throw a `timeout_error` exception.
- Several memory issues and bug fixes from updated Paho C library support.


## Version 1.1 (2019-10-12)

This release was primarily to add MQTT v5 support and server responses.

- MQTT v5 support:
    - **Properties**
        - New `property` class acts something like a std::variant to hold a property of any supported type.
        - New `properties` class is a collection type to hold all the properties for a single transmitted packet.
        - Properties can be added to outbound messages and obtained from received messages.
        - Properties can also be obtained from server responses to requests such as from a _connect_ call. These are available in the `token` objects when they complete.
    - The client object tracks the desired MQTT version that the app requested and/or is currently connected at. Internally this is now required by the `response_options` the need to distinguish between pre-v5 and post-v5 callback functions.
    - MQTT v5 reason codes for requests are available via `token` objects when they complete. They are also available in `exception` objects that are thrown by tokens.
    - Support for subscribe options, like no local subscriptions, etc.
    - Sample applications were added showing how to do basic Remote Procedure Calls (RPC's) with MQTT v5 using the *RESPONSE_TOPIC* and *CORRELATION_DATA* properties. These are *rpc_math_cli* and *rpc_math_srvr* in the _src/samples_ directory.
    - A sample "chat" application was added, showing how to use subscribe options, such as "no local".
- More descriptive error messages (PR #154), integrated into the `mqtt::exception` class. MQTT v5 reason codes are also included in the exceptions when an error occurs.
- Applications can (finally) get server responses from the various ACK packets. These are available through the tokens after they complete, as `connect_response`, `subscribe_response`, and `unsubscribe_response`.
- The `topic` objects can be used to subscribe.
- Applications can register individual callback functions instead of using a `callback` interface object. This allows easy use of lambda functions for callbacks.
- The connect options can take a LWT as a plain message, via `connect_options::set_will_message()`
- New unit tests have started using _Catch2_.
- Tested with Paho C v1.3.1


## Version 1.0.1 (2018-12-12)

This is a bug-fix released aimed mainly at issues with the build system and working towards more "modern" usage of CMake. In addition:

- Support for Paho C v1.2.1
- Fixed a number of build issues, particularly on Windows
- Windows shared libraries (DLL's) now supported
- Several minor bug fixes


##  Version 1.0.0 (2017-07-23)

The initial Paho C++ Client library for memory-managed platforms (Linux, Windows, etc).

- Requires Paho C Client Library v1.2.
- MQTT 3.1 & 3.1.1
- SSL/TLS
- Asynchronous & Synchronous interfaces
- Persistence and off-line buffering
- Automatic reconnect
- High availability.
