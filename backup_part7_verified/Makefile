CXX      := g++
CXXSTD   := -std=c++20
WARN     := -Wall -Wextra
OPT      := -O2
THREADS  := -pthread

CXXFLAGS := $(CXXSTD) $(WARN) $(OPT) -Iinclude
LDFLAGS  := $(THREADS)

SRC_DIR  := src
BUILD_DIR:= build
BIN      := riscv-vm

SOURCES  := $(wildcard $(SRC_DIR)/*.cpp)
OBJECTS  := $(patsubst $(SRC_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(SOURCES))

.PHONY: all clean run test

all: $(BIN)

$(BIN): $(OBJECTS)
	$(CXX) $(OBJECTS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR) $(BIN)
# Build each unit test separately, excluding the application's main.cpp.
TEST_SOURCES := $(wildcard tests/*.cpp)
TEST_BINS := $(patsubst tests/%.cpp,$(BUILD_DIR)/%,$(TEST_SOURCES))
TEST_OBJECTS := $(filter-out $(BUILD_DIR)/main.o,$(OBJECTS))

$(BUILD_DIR)/test_%: tests/test_%.cpp $(TEST_OBJECTS)
	$(CXX) $(CXXFLAGS) $< $(TEST_OBJECTS) -o $@ $(LDFLAGS)

test: $(TEST_BINS)
	@set -e; for test_bin in $(TEST_BINS); do \
		echo "Running $$test_bin"; \
		./$$test_bin; \
	done