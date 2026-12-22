# Vela — development Makefile. CMake is the primary build for CI; this file
# keeps the compiler buildable on machines without CMake installed.
CXX ?= g++
CXXSTD := -std=c++23
# Sanitizer builds are for bug-finding, not speed: -O0 -g0 keeps full UBSan/ASan
# instrumentation while avoiding slow optimized/debug compiles (notably
# sema.cpp on GCC/aarch64 takes minutes at -O2 -g). Callers can still override
# CXXFLAGS (for example -O1 -g0 for optimizer-sensitive checks).
ifeq ($(origin CXXFLAGS), undefined)
  ifneq ($(SAN),)
    CXXFLAGS := -O0 -g0
  else
    CXXFLAGS := -O2 -g
  endif
endif
ifeq ($(findstring clang,$(CXX)),)
SHADOW_FLAG := -Wshadow=local
else
SHADOW_FLAG := -Wshadow -Wno-shadow-field-in-constructor
endif
WARNINGS := -Wall -Wextra -Wpedantic -Wconversion $(SHADOW_FLAG) -Werror -fno-rtti
CPPFLAGS += -Isrc -MMD -MP -DVELA_STDLIB_DIR=\"$(CURDIR)/stdlib\"
LDFLAGS ?=

ifeq ($(SAN),1)
SAN_FLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
else ifeq ($(SAN),ubsan)
SAN_FLAGS := -fsanitize=undefined -fno-omit-frame-pointer
else
SAN_FLAGS :=
endif

BUILD_DIR := build
BIN_DIR := bin

COMMON_SRCS := \
	src/common/source.cpp \
	src/common/diagnostic.cpp \
	src/common/diagnostic_renderer.cpp

FRONT_SRCS := \
	src/front/token.cpp \
	src/front/ast_json.cpp \
	src/front/lexer.cpp \
	src/front/parser.cpp \
	src/front/sema.cpp

FORMAT_SRCS := \
	src/format/archive.cpp \
	src/format/bytecode_codec.cpp \
	src/format/manifest.cpp

MIDDLE_SRCS := \
	src/middle/bytecode_compiler.cpp \
	src/middle/packages.cpp \
	src/middle/pipeline.cpp \
	src/middle/project.cpp

VM_SRCS := \
	src/vm/heap.cpp \
	src/vm/vm.cpp

LIB_SRCS := $(COMMON_SRCS) $(FORMAT_SRCS) $(FRONT_SRCS) $(MIDDLE_SRCS) $(VM_SRCS)
LIB_OBJS := $(LIB_SRCS:%.cpp=$(BUILD_DIR)/obj/%.o)
CLI_OBJ := $(BUILD_DIR)/obj/src/cli/main.o $(BUILD_DIR)/obj/src/cli/repl.o
TEST_SRCS := $(wildcard tests/*.cpp)
TEST_OBJS := $(TEST_SRCS:%.cpp=$(BUILD_DIR)/obj/%.o)

.PHONY: all test smoke check clean fmt

all: $(BIN_DIR)/vela

$(BIN_DIR)/vela: $(LIB_OBJS) $(CLI_OBJ)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(CXXSTD) $(CXXFLAGS) $(SAN_FLAGS) $(LDFLAGS) $^ -o $@

$(BUILD_DIR)/vela_tests: $(LIB_OBJS) $(TEST_OBJS)
	@mkdir -p $(BUILD_DIR)
	$(CXX) $(CXXSTD) $(CXXFLAGS) $(SAN_FLAGS) $(LDFLAGS) $^ -o $@

$(BUILD_DIR)/obj/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXSTD) $(CXXFLAGS) $(WARNINGS) $(SAN_FLAGS) $(CPPFLAGS) -c $< -o $@

test: $(BUILD_DIR)/vela_tests
	./$(BUILD_DIR)/vela_tests

smoke: $(BIN_DIR)/vela
	sh scripts/smoke.sh

check: test smoke

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)

-include $(LIB_OBJS:.o=.d) $(CLI_OBJ:.o=.d) $(TEST_OBJS:.o=.d)
