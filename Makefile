CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -I.
CORE     := core/civ.cpp core/diplomacy.cpp core/engine.cpp core/ed25519.cpp core/update.cpp core/codes.cpp core/seal.cpp core/attest.cpp
RADIO    := radio/serial_port.cpp radio/lora_radio.cpp radio/ble_frag.cpp radio/ble_hci.cpp radio/ble_ad.cpp radio/radio_manager.cpp radio/sx1262.cpp radio/sx1262_linux.cpp radio/gps.cpp

all: build/civ-zero build/test_core build/test_radio build/test_app build/sim_demo build/czpack_check

build/test_core: tests/test_core.cpp $(CORE) $(wildcard core/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tests/test_core.cpp $(CORE) -o $@

build/sim_demo: tools/sim_demo.cpp $(CORE) $(wildcard core/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tools/sim_demo.cpp $(CORE) -o $@

build/test_radio: tests/test_radio.cpp tests/sim_radio.h $(CORE) $(RADIO) $(wildcard core/*.h radio/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tests/test_radio.cpp $(CORE) $(RADIO) -o $@

build/hwprobe: tools/hwprobe.cpp radio/gps.cpp radio/sx1262.cpp radio/sx1262_linux.cpp radio/ble_hci.cpp radio/ble_ad.cpp radio/ble_frag.cpp $(wildcard radio/*.h core/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tools/hwprobe.cpp radio/gps.cpp radio/sx1262.cpp radio/sx1262_linux.cpp radio/ble_hci.cpp radio/ble_ad.cpp radio/ble_frag.cpp -o $@

APP := app/ui.cpp app/scene.cpp app/tones.cpp app/config.cpp app/platform_linux.cpp app/mirror.cpp

build/civ-zero: app/civ_zero.cpp $(APP) $(CORE) $(RADIO) $(wildcard core/*.h radio/*.h app/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) app/civ_zero.cpp $(APP) $(CORE) $(RADIO) -o $@

build/test_app: tests/test_app.cpp $(APP) $(CORE) $(RADIO) $(wildcard core/*.h radio/*.h app/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tests/test_app.cpp $(APP) $(CORE) $(RADIO) -o $@

build/czpack_check: tools/czpack_check.cpp $(CORE) $(wildcard core/*.h)
	@mkdir -p build && $(CXX) $(CXXFLAGS) tools/czpack_check.cpp $(CORE) -o $@

test: build/test_core build/test_radio build/test_app
	./build/test_core
	./build/test_radio
	./build/test_app

# Python signs, the shipping C++ verifier checks (needs: pip install cryptography)
e2e: build/czpack_check
	./tests/e2e_update.sh

demo: build/sim_demo
	./build/sim_demo

clean:
	rm -rf build
.PHONY: all test demo e2e clean
