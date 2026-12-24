# make            compile build/azur
# make test       lance tous les tests
# make valgrind   relance les tests en cherchant les fuites et accès invalides
# make asan       même recherche avec AddressSanitizer, sans Valgrind
# make clean      supprime build/

CC = gcc
CFLAGS = -std=c17 -Wall -Wextra -Werror -g -I$(shell llvm-config --includedir)
LLVM_LIBS = $(shell llvm-config --ldflags --libs)

# Arrêt à la première erreur trouvée, pour que le test échoue.
SANITIZERS = -fsanitize=address,undefined -fno-sanitize-recover=all

# Un nouveau fichier de src/ s'ajoute ici (sauf main.c, absent des tests C).
SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/parser.c src/modules.c \
          src/checker.c src/format.c \
          src/codegen.c src/diagnostic.c
OBJECTS = $(SOURCES:src/%.c=build/%.o)

# Le lexer seul n'a pas besoin de LLVM.
LEXER_SOURCES = src/lexer.c src/memory.c src/ast.c src/types.c src/diagnostic.c

all: build/azur

# runtime.o n'est pas dans azur : celui-ci le lie à chaque programme compilé.
build/azur: build/main.o $(OBJECTS) build/runtime.o build/prelude.azr
	$(CC) build/main.o $(OBJECTS) $(LLVM_LIBS) -o $@

# Les fonctions fournies par Azur et écrites en Azur, lues à chaque compilation.
build/prelude.azr: runtime/prelude.azr | build
	cp $< $@

build/test_lexer: build/test_lexer.o $(LEXER_SOURCES:src/%.c=build/%.o)
	$(CC) $^ -o $@

# -MMD note les .h utilisés par chaque .c : modifier un .h recompile ce qu'il faut.
build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -MMD -c $< -o $@

build/%.o: runtime/%.c | build
	$(CC) $(CFLAGS) -O2 -MMD -c $< -o $@

build/%.o: tests/%.c | build
	$(CC) $(CFLAGS) -Isrc -MMD -c $< -o $@

build:
	mkdir -p build

test: build/azur build/test_lexer
	build/test_lexer
	tests/run_programs.sh build/azur
	tests/run_depth.sh build/azur
	tests/run_build.sh build/azur
	tests/run_format.sh build/azur
	tests/run_guide.sh build/azur
	tests/run_leaks.sh build/azur

valgrind: build/azur build/test_lexer
	tests/run_valgrind.sh

# Compilé à part : les fichiers .o normaux ne contiennent pas ces vérifications.
asan: build/runtime.o build/prelude.azr | build
	$(CC) $(CFLAGS) $(SANITIZERS) src/main.c $(SOURCES) $(LLVM_LIBS) -o build/azur_asan
	$(CC) $(CFLAGS) $(SANITIZERS) -Isrc tests/test_lexer.c $(LEXER_SOURCES) -o build/test_lexer_asan
	build/test_lexer_asan
	tests/run_programs.sh build/azur_asan
	tests/run_depth.sh build/azur_asan
	tests/run_build.sh build/azur_asan
	tests/run_format.sh build/azur_asan

clean:
	rm -rf build

-include $(wildcard build/*.d)

.PHONY: all test valgrind asan clean
