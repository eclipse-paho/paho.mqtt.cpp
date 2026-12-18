#!/bin/bash -eu
#
# Builds the fuzz targets in test/fuzz for ClusterFuzzLite (and OSS-Fuzz).
# Run inside the image from .clusterfuzzlite/Dockerfile, which sets CC, CXX, CFLAGS,
# CXXFLAGS, LIB_FUZZING_ENGINE, SRC, WORK and OUT. CMake picks the flags up from the
# environment, so the libraries are built with the same sanitizer as the targets.
#
# Static, without SSL, and with Paho C from the submodule, which PAHO_WITH_MQTT_C
# builds with PAHO_HIGH_PERFORMANCE, so that the sanitizers see every allocation.

BUILD=$WORK/build.paho
rm -rf "$BUILD"
cmake -S "$SRC/paho.mqtt.cpp" -B "$BUILD" \
	-DCMAKE_BUILD_TYPE=Debug \
	-DPAHO_WITH_MQTT_C=TRUE \
	-DPAHO_BUILD_STATIC=TRUE -DPAHO_BUILD_SHARED=FALSE \
	-DPAHO_WITH_SSL=FALSE \
	-DPAHO_BUILD_EXAMPLES=FALSE -DPAHO_BUILD_TESTS=FALSE \
	-DPAHO_BUILD_DOCUMENTATION=FALSE -DPAHO_ENABLE_CPACK=FALSE
cmake --build "$BUILD" --target paho-mqttpp3-static -j"$(nproc)"

LIBCPP=$(find "$BUILD/src" -name 'libpaho-mqttpp3*.a' | head -1)
LIBC=$(find "$BUILD/externals" -name 'libpaho-mqtt3a*.a' | head -1)

for src in "$SRC"/paho.mqtt.cpp/test/fuzz/fuzz_*.cpp; do
	name=$(basename "$src" .cpp)
	$CXX $CXXFLAGS -std=c++17 -I"$SRC/paho.mqtt.cpp/include" -I"$BUILD/generated" \
		-I"$SRC/paho.mqtt.cpp/externals/paho.mqtt.c/src" -I"$BUILD/externals/paho.mqtt.c/src" \
		"$src" -o "$OUT/$name" $LIB_FUZZING_ENGINE "$LIBCPP" "$LIBC" -lpthread
done

# Small seed corpora, so that fuzzing starts from valid inputs
seeds() {
	local name=$1; shift
	local dir=$WORK/seeds_$name i=0
	rm -rf "$dir"; mkdir -p "$dir"
	for s in "$@"; do printf "$s" > "$dir/seed$i"; i=$((i+1)); done
	(cd "$dir" && zip -q "$OUT/${name}_seed_corpus.zip" seed*)
}
seeds fuzz_topic_matcher \
	'+sport/tennis/#\n+sport/+/player1\n?sport/tennis/player1\n?sport/tennis\n' \
	'+sport\n+sport/#\n+#\n?sport\n-sport/#\n?sport\n' \
	'+$SYS/#\n++/monitor\n?$SYS/monitor\n?home/monitor\n' \
	'+a/b\n++/#\n-+/#\np\n?a/b\n' \
	'+/#\n+//+\n+/+/\n?//\n?/\n'
seeds fuzz_properties \
	'\x00' \
	'\x05\x01\x01\x23\x00\x05' \
	'\x0e\x03\x00\x04text\x26\x00\x01k\x00\x01v' \
	'\x06\x0b\x80\x80\x01\x01\x00' \
	'\x17\x02\x00\x00\x0e\x10\x09\x00\x04\x01\x02\x03\x04\x08\x00\x05reply\x21\x00\x0a'
