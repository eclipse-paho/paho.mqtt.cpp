# Fuzz targets

libFuzzer targets:

- `fuzz_topic_matcher.cpp`: `topic_matcher` with filters inserted, removed and pruned, its
  matches for a topic compared with the filters for which `topic_filter::matches()` is true.
- `fuzz_properties.cpp`: MQTT v5 property lists read by Paho C, as received from a server,
  wrapped in `properties`, copied, rebuilt with the `property` constructors and serialized.
  Reading the lists is fuzzed in Paho C itself; the input is padded so that the
  out-of-bounds read of Paho C up to v1.3.16 (eclipse-paho/paho.mqtt.c#1703) stays in the
  buffer. With the undefined sanitizer, Paho C v1.3.16 also reports the signed shift in
  `readInt4()`, which is fixed in Paho C after v1.3.16.

They are built and run by ClusterFuzzLite, which uses the OSS-Fuzz toolchain. The build is
in `.clusterfuzzlite/`, and the workflow is `.github/workflows/fuzz.yml`, which runs only
on request: from the Actions tab, or by pushing a branch named `fuzz/<anything>`.

To build and run them locally, with Docker and a checkout of
[OSS-Fuzz](https://github.com/google/oss-fuzz):

```
cd oss-fuzz
python3 infra/helper.py build_image --external /path/to/paho.mqtt.cpp
python3 infra/helper.py build_fuzzers --external --sanitizer address /path/to/paho.mqtt.cpp
python3 infra/helper.py run_fuzzer --external /path/to/paho.mqtt.cpp fuzz_topic_matcher
```

To reproduce a crash from a CI run, download the crash artifact and run
`python3 infra/helper.py reproduce --external /path/to/paho.mqtt.cpp <target> <crash file>`.
