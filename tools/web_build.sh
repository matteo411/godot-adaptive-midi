#!/usr/bin/env bash
# Builds the engine for web pages: bin/web/amidi.js, plain JavaScript (no WebAssembly,
# which some hosts' content policies block) that runs on a page or in an AudioWorklet.
# Needs Emscripten on PATH (source emsdk_env.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p bin/web
em++ -std=c++17 -O3 -Isrc -Ithirdparty \
	src/core/song.cpp src/core/bank.cpp src/core/fx.cpp src/core/engine.cpp src/web/amidi_web.cpp \
	-fno-exceptions -fno-rtti \
	-sWASM=0 -sENVIRONMENT=web,worker,shell -sMODULARIZE=1 -sEXPORT_NAME=AdaptiveMidi \
	-sALLOW_MEMORY_GROWTH=1 -sINITIAL_MEMORY=33554432 -sFILESYSTEM=0 \
	-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAPF32,stringToNewUTF8,UTF8ToString \
	-o bin/web/amidi.js
ls -la bin/web/amidi.js
