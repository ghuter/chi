.POSIX:
.SUFFIXES: .o .c

CFLAGS = -g3 -Og -Wall -Wextra -pedantic -I./lib

BIN = lexer parser analyzer mapper c0 gen

all: $(BIN)

GEN_OBJ = fatarena.o map.o token.o lex.o parser.o analyzer.o gen.o
gen: $(GEN_OBJ) main-c0gen.c
	$(CC) $(CFLAGS) $(LDFLAGS) main-c0gen.c -o $@ $(GEN_OBJ)

MAIN_ANALYZER_OBJ = fatarena.o token.o map.o lex.o parser.o analyzer.o
analyzer: $(MAIN_ANALYZER_OBJ) main-analyzer.c
	$(CC) $(CFLAGS) $(LDFLAGS) main-analyzer.c -o analyzer $(MAIN_ANALYZER_OBJ)

analyzer.o: analyzer.c
	$(CC) $(CFLAGS) -c analyzer.c -o analyzer.o

MAIN_PARSER_OBJ = fatarena.o token.o map.o lex.o parser.o
parser: $(MAIN_PARSER_OBJ) main-parser.c
	$(CC) $(CFLAGS) $(LDFLAGS) main-parser.c -o parser $(MAIN_PARSER_OBJ)

parser.o: parser.c
	$(CC) $(CFLAGS) -c parser.c -o parser.o

LEXER_OBJS = map.o lexer.o lex.o fatarena.o token.o
lexer: $(LEXER_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(LEXER_OBJS)

MAPPER_OBJS = mapper.o fatarena.o map.o
mapper: $(MAPPER_OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(MAPPER_OBJS)

c0: c0.c lib/c0.h
	$(CC) $(CFLAGS) $(LDFLAGS) c0.c -o $@

token.o: lib/token.c
	$(CC) $(CFLAGS) -c lib/token.c -o $@

fatarena.o: lib/fatarena.c
	$(CC) $(CFLAGS) -c lib/fatarena.c -o $@

map.o: lib/map.c
	$(CC) $(CFLAGS) -c lib/map.c -o $@

.c.o:
	$(CC) $(CFLAGS) -c $<


format:
	astyle -q -Z -n -A3 -t8 -p -xg -H -j -xB *.[ch]
	astyle -q -Z -n -A3 -t8 -p -xg -H -j -xB lib/*.[ch]

clean:
	rm -f $(BIN)
	rm -f *.o
	rm -f tests/*.err
	rm -f tests/*.res
	rm -f tests/*/*.err
	rm -f tests/*/*.res
	rm -f tests/*/*.stderr
	rm -f tests/tests-runtime/*.o
	rm -f tests/tests-runtime/*.bin

tests: $(BIN)
	sh tests/test.sh ./lexer tests/tests-lexer
	sh tests/test.sh ./parser tests/tests-parser
	sh tests/test.sh ./analyzer tests/tests-analyzer
	sh tests/test.sh ./gen tests/tests-c0gen
	sh tests/test-c0gen-compile.sh ./gen tests/tests-c0gen

runtime-test:
	sh tests/tests-runtime/run.sh

e2e: $(BIN)
	sh tests/e2e.sh ./chic tests/e2e examples

feature-test: $(BIN)
	sh tests/planned/run.sh ./chic

stdlib-test: $(BIN)
	sh tests/e2e.sh ./chic tests/stdlib

check: tests runtime-test e2e feature-test stdlib-test

rebuild-test:
	sh tests/build-test.sh ./lexer tests/tests-lexer
	sh tests/build-test.sh ./parser tests/tests-parser
	sh tests/build-test.sh ./analyzer tests/tests-analyzer
	sh tests/build-test.sh ./gen tests/tests-c0gen

.PHONY: all clean format rebuild-test tests runtime-test e2e feature-test stdlib-test check
