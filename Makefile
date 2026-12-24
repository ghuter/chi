.POSIX:
.SUFFIXES:

CC = cc
CFLAGS = -g3 -Og -Wall -Wextra -pedantic
CPPFLAGS += -Isrc -I.
LDFLAGS ?=

BUILD = build
BIN = $(BUILD)/lexer $(BUILD)/parser $(BUILD)/analyzer \
	$(BUILD)/mapper $(BUILD)/c0 $(BUILD)/gen

SUPPORT_OBJ = $(BUILD)/fatarena.o $(BUILD)/map.o $(BUILD)/token.o
LEXER_OBJ = $(BUILD)/lex.o
PARSER_OBJ = $(BUILD)/parser.o
ANALYZER_OBJ = $(BUILD)/analyzer.o
GEN_OBJ = $(BUILD)/gen.o

all: $(BIN)

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/mapper.o: src/tools/mapper.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/fatarena.o: src/lib/fatarena.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/map.o: src/lib/map.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/token.o: src/lib/token.c | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/lexer: $(BUILD)/main-lexer.o $(SUPPORT_OBJ) $(LEXER_OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/parser: $(BUILD)/main-parser.o $(SUPPORT_OBJ) $(LEXER_OBJ) $(PARSER_OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/analyzer: $(BUILD)/main-analyzer.o $(SUPPORT_OBJ) $(LEXER_OBJ) \
		$(PARSER_OBJ) $(ANALYZER_OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/gen: $(BUILD)/main-gen.o $(SUPPORT_OBJ) $(LEXER_OBJ) $(PARSER_OBJ) \
		$(ANALYZER_OBJ) $(GEN_OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/mapper: $(BUILD)/mapper.o $(BUILD)/fatarena.o $(BUILD)/map.o
	$(CC) $(CFLAGS) $(LDFLAGS) $^ -o $@

$(BUILD)/c0: src/tools/c0.c runtime/c0.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) src/tools/c0.c -o $@

-include $(wildcard $(BUILD)/*.d)

format:
	astyle -q -Z -n -A3 -t8 -p -xg -H -j -xB src/*.[ch]
	astyle -q -Z -n -A3 -t8 -p -xg -H -j -xB src/lib/*.[ch]
	astyle -q -Z -n -A3 -t8 -p -xg -H -j -xB src/tools/*.[ch]

clean:
	rm -rf $(BUILD)
	rm -f lexer parser analyzer mapper c0 gen *.o
	rm -f tests/*.err
	rm -f tests/*.res
	rm -f tests/*/*.err
	rm -f tests/*/*.res
	rm -f tests/*/*.stderr
	rm -f tests/tests-runtime/*.o
	rm -f tests/tests-runtime/*.bin

tests: $(BIN)
	sh tests/test.sh $(BUILD)/lexer tests/tests-lexer
	sh tests/test.sh $(BUILD)/parser tests/tests-parser
	sh tests/test.sh $(BUILD)/analyzer tests/tests-analyzer
	sh tests/test.sh $(BUILD)/gen tests/tests-c0gen
	sh tests/test-c0gen-compile.sh $(BUILD)/gen tests/tests-c0gen

runtime-test:
	sh tests/tests-runtime/run.sh

e2e: $(BIN)
	sh tests/e2e.sh ./chic tests/e2e examples

feature-test: $(BIN)
	sh tests/planned/run.sh ./chic

stdlib-test: $(BIN)
	sh tests/e2e.sh ./chic tests/stdlib

check: tests runtime-test e2e feature-test stdlib-test

rebuild-test: $(BIN)
	sh tests/build-test.sh $(BUILD)/lexer tests/tests-lexer
	sh tests/build-test.sh $(BUILD)/parser tests/tests-parser
	sh tests/build-test.sh $(BUILD)/analyzer tests/tests-analyzer
	sh tests/build-test.sh $(BUILD)/gen tests/tests-c0gen

.PHONY: all clean format rebuild-test tests runtime-test e2e feature-test \
	stdlib-test check
