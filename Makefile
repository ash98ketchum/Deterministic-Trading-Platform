# Paths are relative on purpose: the parent folder name contains ':' and a space.
# macOS keeps these libraries in Homebrew's folders; Linux has them on the default path.
ifeq ($(shell uname -s),Darwin)
OPENSSL ?= $(shell brew --prefix openssl@3)
ZSTD    ?= $(shell brew --prefix zstd)
LIBINC  := -I$(OPENSSL)/include -I$(ZSTD)/include
LDFLAGS := -L$(OPENSSL)/lib -L$(ZSTD)/lib
endif
CXX      := clang++
CXXFLAGS := -std=c++20 -O2 -ffp-contract=off -g -Wall -Wextra -Wpedantic -Isrc $(LIBINC) -pthread
NETLIBS  := -lssl -lcrypto
HDRS     := $(wildcard src/*.hpp)

all: build/recorder build/replay build/tests build/strategy_tests build/sim_tests build/history build/research_bars build/research_ticks build/research_tests build/train build/scoreboard build/score_tests build/risk_tests build/research_maker build/maker_tests build/research_mix build/trend build/trend_tests build/trend_mutant

build/recorder: src/recorder.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) $(NETLIBS) -lzstd
build/replay: src/replay.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lcrypto -lzstd
build/tests: tests/tests.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) $(NETLIBS) -lzstd
build/strategy_tests: tests/strategy_tests.cpp tests/market.hpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) -lzstd
build/sim_tests: tests/sim_tests.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) -lzstd
build/history: src/history.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) $(NETLIBS)
build/research_bars: src/research_bars.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@
build/research_ticks: src/research_ticks.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lzstd
build/research_tests: tests/research_tests.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) -lzstd
build/train: src/train.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lcrypto -lzstd
build/scoreboard: src/scoreboard.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lcrypto -lzstd
build/score_tests: tests/score_tests.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) -lcrypto -lzstd
build/risk_tests: tests/risk_tests.cpp tests/market.hpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) -lzstd
build/research_maker: src/research_maker.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lcrypto -lzstd
build/research_mix: src/research_mix.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) -lzstd
build/maker_tests: tests/maker_tests.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@
# The program checks at run time that it was built from the frozen files (the list kSources in trend.cpp).
TREND_SRC := research/03_specification.md Makefile src/trend.cpp src/trend.hpp src/klines.hpp src/fixed.hpp src/messages.hpp src/order_book.hpp src/net.hpp src/history.cpp
build/trend: src/trend.cpp $(HDRS) $(TREND_SRC) | build
	$(CXX) $(CXXFLAGS) -DTREND_IDS='"$(shell git hash-object $(TREND_SRC) 2>/dev/null)"' $< -o $@ $(LDFLAGS) $(NETLIBS)
build/trend_tests: tests/trend_tests.cpp src/trend.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) $(NETLIBS)
# The same tests on a copy that decides with the close of day d instead of d-1. They must fail.
build/trend_mutant: tests/trend_tests.cpp src/trend.cpp $(HDRS) | build
	mkdir -p build/mutant
	cp src/trend.cpp build/mutant/trend.cpp
	sed 's/signal_day = d - 1;/signal_day = d;/' src/trend.hpp > build/mutant/trend.hpp
	! cmp -s src/trend.hpp build/mutant/trend.hpp
	$(CXX) -Ibuild/mutant $(CXXFLAGS) -fsanitize=address,undefined $< -o $@ $(LDFLAGS) $(NETLIBS)
build:
	mkdir -p build
test: build/tests build/strategy_tests build/sim_tests build/research_tests build/score_tests build/risk_tests build/maker_tests build/trend_tests build/trend_mutant
	./build/tests
	./build/strategy_tests
	./build/sim_tests
	./build/research_tests
	./build/score_tests
	./build/risk_tests
	./build/maker_tests
	./build/trend_tests
	./build/trend_tests expect-mutant ./build/trend_mutant
# Needs the network and the candle files (TREND_DATA=<folder> for other ones). Checks candles only; calculates no result.
trend-data-check: build/trend_tests
	./build/trend_tests real-data
clean:
	rm -rf build
.PHONY: all test trend-data-check clean
