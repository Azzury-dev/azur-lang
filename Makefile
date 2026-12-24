# make            builds build/azur
# make test       runs all the tests
# make valgrind   reruns the tests looking for leaks and invalid accesses
# make asan       same search with AddressSanitizer, without Valgrind
# make install    installs azur in ~/.local (make install PREFIX=/other/folder)
# make uninstall  removes it
# make vscode     builds build/azur.vsix, the extension for VS Code
# make clean      removes build/

CC = gcc
CFLAGS = -std=c17 -Wall -Wextra -Werror -g -I$(shell llvm-config --includedir)
LLVM_LIBS = $(shell llvm-config --ldflags --libs)

# Stop at the first error found, so that the test fails.
SANITIZERS = -fsanitize=address,undefined -fno-sanitize-recover=all

# A new file in src/ is added here (except main.c, which is not in the C tests).
SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/parser.c src/modules.c \
          src/checker.c src/suggestions.c src/captures.c src/nil_tracking.c src/format.c \
          src/codegen.c src/diagnostic.c src/files.c src/sha256.c src/version.c \
          src/project.c src/source.c src/packages.c
OBJECTS = $(SOURCES:src/%.c=build/%.o)

# The C part of the compiled programs.
RUNTIME = build/runtime.o build/library.a

# The files provided by Azur: the prelude, and those imported with "std/...".
LIBRARY = build/prelude.azr $(patsubst runtime/%,build/%,$(wildcard runtime/std/*.azr))

# The lexer alone does not need LLVM.
LEXER_SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/diagnostic.c

all: build/azur

# RUNTIME is not in azur: azur links it into each compiled program.
build/azur: build/main.o $(OBJECTS) $(RUNTIME) $(LIBRARY)
	$(CC) build/main.o $(OBJECTS) $(LLVM_LIBS) -o $@

# The functions provided by Azur and written in Azur, read on each compilation.
build/%.azr: runtime/%.azr | build/std
	cp $< $@

build/test_lexer: build/test_lexer.o $(LEXER_SOURCES:src/%.c=build/%.o)
	$(CC) $^ -o $@

# -MMD records the .h files used by each .c: changing a .h rebuilds what is needed.
build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -MMD -c $< -o $@

# One section per function: the linker can then leave out those the program does not use.
build/%.o: runtime/%.c | build
	$(CC) $(CFLAGS) -O2 -ffunction-sections -fdata-sections -MMD -c $< -o $@

# In an archive, the linker only takes the files that the program needs.
build/library.a: build/library.o build/coroutine.o build/network.o
	$(AR) rcs $@ $^

build/%.o: tests/%.c | build
	$(CC) $(CFLAGS) -Isrc -MMD -c $< -o $@

build build/std:
	mkdir -p $@

test: build/azur build/test_lexer
	build/test_lexer
	tests/run_programs.sh build/azur
	tests/run_depth.sh build/azur
	tests/run_build.sh build/azur
	tests/run_format.sh build/azur
	tests/run_packages.sh build/azur
	tests/run_network.sh build/azur
	tests/run_discord.sh build/azur
	tests/run_guide.sh build/azur
	tests/run_leaks.sh build/azur

valgrind: build/azur build/test_lexer
	tests/run_valgrind.sh
	tests/run_network.sh build/azur valgrind --quiet --leak-check=full
	tests/run_discord.sh build/azur valgrind --quiet --leak-check=full

# Built separately: the normal .o files do not contain these checks.
asan: $(RUNTIME) $(LIBRARY) | build
	$(CC) $(CFLAGS) $(SANITIZERS) src/main.c $(SOURCES) $(LLVM_LIBS) -o build/azur_asan
	$(CC) $(CFLAGS) $(SANITIZERS) -Isrc tests/test_lexer.c $(LEXER_SOURCES) -o build/test_lexer_asan
	build/test_lexer_asan
	tests/run_programs.sh build/azur_asan
	tests/run_depth.sh build/azur_asan
	tests/run_build.sh build/azur_asan
	tests/run_format.sh build/azur_asan
	tests/run_packages.sh build/azur_asan

# azur looks for its files beside the real executable: the link in bin leads there.
PREFIX = $(HOME)/.local
INSTALLED = $(DESTDIR)$(PREFIX)/lib/azur

install: build/azur
	@case "$(PREFIX)" in /*) ;; *) echo "PREFIX must start with /"; exit 1;; esac
	rm -rf "$(INSTALLED)"
	mkdir -p "$(INSTALLED)" "$(DESTDIR)$(PREFIX)/bin"
	cp -r build/azur build/runtime.o build/library.a build/prelude.azr build/std "$(INSTALLED)"
	ln -sfn ../lib/azur/azur "$(DESTDIR)$(PREFIX)/bin/azur"
	@echo "Installed: $(PREFIX)/bin/azur"

# A .vsix is a zip with a folder called extension.
vscode: | build
	rm -rf build/extension build/azur.vsix
	cp -r editors/vscode build/extension
	cd build && python3 -m zipfile -c azur.vsix extension
	@echo "To install it: code --install-extension build/azur.vsix"

uninstall:
	rm -rf "$(INSTALLED)"
	rm -f "$(DESTDIR)$(PREFIX)/bin/azur"

clean:
	rm -rf build

-include $(wildcard build/*.d)

.PHONY: all test valgrind asan install vscode uninstall clean
