# Build and test the self-hosted Chi compiler.
#
# Run from the selfhost/ directory (or use `make -C selfhost`):
#   make            bootstrap-build build/chic-self with the root ../chic
#   make bootstrap  same as `make`
#   make selfhost   use build/chic-self to build the second-generation compiler
#   make test       run the selfhost test suite (tests/run.sh)
#   make clean      remove build outputs

.POSIX:
.SUFFIXES:

CC = cc
ROOT ?= ..
BOOTSTRAP ?= $(ROOT)/chic
BUILD = build
COMPILER = $(BUILD)/chic-self
SRC = $(wildcard src/*.chi)
STD = $(wildcard $(ROOT)/std/*.chi)
CCFLAGS = -std=gnu11 -Wno-builtin-declaration-mismatch

all: bootstrap

bootstrap: $(COMPILER)

$(BUILD):
	mkdir -p $(BUILD)

# The existing root driver is used only as a bootstrap: it compiles this
# source tree to C and builds the first-generation native compiler.
$(COMPILER): $(SRC) $(STD) | $(BUILD)
	$(BOOTSTRAP) -b -I $(ROOT) -o $(BUILD)/chic-self.c0 src/main.chi

# Self-host check: the new compiler compiles its own source to C, which is
# compiled with cc into a second-generation native compiler.
selfhost: $(COMPILER)
	./$(COMPILER) -I $(ROOT) --runtime $(ROOT)/runtime/c0.h -o $(BUILD)/chic-self.gen2.c0 src/main.chi
	$(CC) $(CCFLAGS) -x c $(BUILD)/chic-self.gen2.c0 -o $(BUILD)/chic-self.gen2

test: $(COMPILER)
	sh tests/run.sh

clean:
	rm -rf $(BUILD)

.PHONY: all bootstrap selfhost test clean
