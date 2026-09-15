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

.PHONY: all clean run

all: $(BIN)

$(BIN): $(OBJECTS)
	$(CXX) $(OBJECTS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.cpp | $(BUILD_DIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

clean:
	rm -rf $(BUILD_DIR) $(BIN)
