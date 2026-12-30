# make            builds build/azur
# make test       runs all the tests
# make valgrind   reruns the tests looking for leaks and invalid accesses
# make asan       same search with AddressSanitizer, without Valgrind
# make install    installs azur in ~/.local (make install PREFIX=/other/folder)
# make uninstall  removes it
# make vscode     builds build/azur.vsix, the extension for VS Code
# make clean      removes build/
#
# BUNDLE=yes puts libcurl and LLVM in what is built, for a computer that has neither: see
# docs/releasing.md. It is always so on Windows.

# Windows needs MSYS2, in its UCRT64 terminal. This variable comes from Windows itself.
ifeq ($(OS),Windows_NT)
SYSTEM = windows
EXE = .exe
BUNDLE = yes
else
SYSTEM = linux
EXE =
endif

CC = gcc
WINDRES = windres
CFLAGS = -std=c17 -Wall -Wextra -Werror -g -I$(shell $(LLVM_CONFIG) --includedir)
LLVM_CONFIG = llvm-config
LLVM_LIBS = $(shell $(LLVM_CONFIG) --ldflags --libs)

# Stop at the first error found, so that the test fails.
SANITIZERS = -fsanitize=address,undefined -fno-sanitize-recover=all

# A new file in src/ is added here (except main.c, which is not in the C tests).
SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/parser.c src/modules.c \
          src/checker.c src/suggestions.c src/captures.c src/nil_tracking.c src/format.c \
          src/codegen.c src/diagnostic.c src/files.c src/sha256.c src/version.c \
          src/project.c src/source.c src/packages.c src/linker.c src/linker_$(SYSTEM).c \
          src/system_$(SYSTEM).c src/text.c src/lsp.c src/json.c src/locations.c \
          src/documents.c src/names.c src/cursor.c src/describe.c src/completion.c src/rename.c
OBJECTS = $(SOURCES:src/%.c=build/%.o)

# The C part of the compiled programs.
RUNTIME = build/runtime.o build/library.a

# The files provided by Azur: the prelude, and those imported with "std/...".
LIBRARY = build/prelude.azr $(patsubst runtime/%,build/%,$(wildcard runtime/std/*.azr))

# The lexer alone does not need LLVM.
LEXER_SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/diagnostic.c src/files.c \
                src/sha256.c src/system_$(SYSTEM).c

ifeq ($(BUNDLE),yes)
BUNDLED = build/lib/libcurl.a
CFLAGS += -DCURL_STATICLIB
ifeq ($(SYSTEM),linux)
# The code of LLVM and of the C++ library goes into azur. The C library stays that of the system.
LLVM_LIBS = $(shell $(LLVM_CONFIG) --link-static --ldflags --libs x86 passes) \
            -l:libzstd.a -l:libz.a -l:libstdc++.a -static-libgcc -lm
endif
endif

# On Windows: the linker, its DLLs, the libraries of MinGW-w64, and a large stack as on Linux.
ifeq ($(SYSTEM),windows)
BUNDLED += build/lib/crt2.o build/lib/manifest.o
WINDOWS_PARTS = build/lib/manifest.o -Wl,--stack,16777216
endif

all: build/azur$(EXE)

# RUNTIME is not in azur: azur links it into each compiled program.
build/azur$(EXE): build/main.o $(OBJECTS) $(RUNTIME) $(LIBRARY) $(BUNDLED)
	$(CC) build/main.o $(OBJECTS) $(LLVM_LIBS) $(WINDOWS_PARTS) -o $@

# network.c is compiled with the .h files of this libcurl.
build/lib/libcurl.a: release/build_curl.sh | build/lib
	SYSTEM=$(SYSTEM) CC="$(CC)" AR="$(AR)" release/build_curl.sh build/curl
	cp build/curl/libcurl.a $@

ifeq ($(BUNDLE),yes)
build/network.o: CFLAGS := -Ibuild/curl/include $(CFLAGS)
build/network.o: build/lib/libcurl.a
endif

build/lib/crt2.o: windows/collect.sh | build/lib
	CC="$(CC)" windows/collect.sh build

build/lib/manifest.o: windows/manifest.rc windows/azur.manifest | build/lib
	$(WINDRES) windows/manifest.rc -O coff -o $@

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
build/library.a: build/library.o build/coroutine.o build/network.o build/platform_$(SYSTEM).o \
                 build/switch_$(SYSTEM).o build/keyboard.o build/keyboard_$(SYSTEM).o
	$(AR) rcs $@ $^

build/%.o: tests/%.c | build
	$(CC) $(CFLAGS) -Isrc -MMD -c $< -o $@

build build/std build/lib:
	mkdir -p $@

# Each test works in its own folder of build/: make -j8 test runs several of them together.
TESTS = programs depth build format packages network discord guide leaks lsp extension terminal
ASAN_TESTS = programs depth build format packages lsp

test: $(TESTS:%=test_%) run_test_lexer
ifeq ($(SYSTEM),windows)
test: test_ctrl_c
endif

run_test_lexer: build/test_lexer
	build/test_lexer

$(TESTS:%=test_%): test_%: build/azur$(EXE)
	tests/run_$*.sh build/azur

test_ctrl_c: build/azur$(EXE)
	python3 tests/windows/ctrl_c.py build/azur.exe build/ctrl_c

valgrind: build/azur build/test_lexer
	tests/run_valgrind.sh
	tests/run_network.sh build/azur valgrind --quiet --leak-check=full
	tests/run_discord.sh build/azur valgrind --quiet --leak-check=full

asan: $(ASAN_TESTS:%=asan_%) run_test_lexer_asan

run_test_lexer_asan: build/test_lexer_asan
	build/test_lexer_asan

$(ASAN_TESTS:%=asan_%): asan_%: build/azur_asan
	tests/run_$*.sh build/azur_asan

# Built separately, each time: the normal .o files do not contain these checks.
build/azur_asan: force $(RUNTIME) $(LIBRARY) | build
	$(CC) $(CFLAGS) $(SANITIZERS) src/main.c $(SOURCES) $(LLVM_LIBS) -o $@

build/test_lexer_asan: force | build
	$(CC) $(CFLAGS) $(SANITIZERS) -Isrc tests/test_lexer.c $(LEXER_SOURCES) -o $@

force:

# azur looks for its files beside the real executable: the link in bin leads there. Windows has no
# such link: there, the installer of windows/setup.iss is for the users, not make install.
PREFIX = $(HOME)/.local
INSTALLED = $(DESTDIR)$(PREFIX)/lib/azur

install: build/azur$(EXE)
	@case "$(PREFIX)" in /*|[A-Z]:/*) ;; *) echo "PREFIX must start with /"; exit 1;; esac
	rm -rf "$(INSTALLED)"
	mkdir -p "$(INSTALLED)" "$(DESTDIR)$(PREFIX)/bin"
	cp -r build/azur$(EXE) build/runtime.o build/library.a build/prelude.azr build/std \
	    $(if $(BUNDLED),build/lib) "$(INSTALLED)"
ifeq ($(SYSTEM),windows)
	cp build/*.exe build/*.dll "$(INSTALLED)"
	@echo "Installed in $(PREFIX)/lib/azur: add this folder to PATH"
else
	ln -sfn ../lib/azur/azur "$(DESTDIR)$(PREFIX)/bin/azur"
	@echo "Installed: $(PREFIX)/bin/azur"
endif

# A .vsix is a zip with a folder called extension.
vscode: | build
	rm -rf build/extension build/azur.vsix
	cp -r editors/vscode build/extension
	cp LICENSE build/extension
	cd build && python3 -m zipfile -c azur.vsix extension
	@echo "To install it: code --install-extension build/azur.vsix"

uninstall:
	rm -rf "$(INSTALLED)"
	rm -f "$(DESTDIR)$(PREFIX)/bin/azur"

clean:
	rm -rf build

-include $(wildcard build/*.d)

.PHONY: all test valgrind asan install vscode uninstall clean force run_test_lexer test_ctrl_c \
        run_test_lexer_asan $(TESTS:%=test_%) $(ASAN_TESTS:%=asan_%)
