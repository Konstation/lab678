CXX      ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -O2

ZMQ_CFLAGS := $(shell pkg-config --cflags libzmq 2>/dev/null)
LDLIBS     := $(shell pkg-config --libs libzmq 2>/dev/null || echo -lzmq)

BIN := build/manager build/compute

all: $(BIN)

build/%: src/%.cpp | build
	$(CXX) $(CXXFLAGS) $(ZMQ_CFLAGS) $< -o $@ $(LDLIBS)

build:
	mkdir -p build

clean:
	rm -rf build

.PHONY: all clean
