# ClusterFuzzLite build image for the Paho MQTT C++ client: see .clusterfuzzlite/build.sh
# and .github/workflows/fuzz.yml. The base image is the OSS-Fuzz clang toolchain.
FROM gcr.io/oss-fuzz-base/base-builder:v1
RUN apt-get update && apt-get install -y cmake zip
COPY . $SRC/paho.mqtt.cpp
WORKDIR $SRC/paho.mqtt.cpp
RUN git submodule update --init --depth 1 externals/paho.mqtt.c
COPY .clusterfuzzlite/build.sh $SRC/
