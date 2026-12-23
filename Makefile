# make            compile build/azur
# make test       lance tous les tests
# make valgrind   relance les tests en cherchant les fuites et accès invalides
# make asan       même recherche avec AddressSanitizer, sans Valgrind
# make clean      supprime build/

CC = gcc
CFLAGS = -std=c17 -Wall -Wextra -Werror -g
# --error-exitcode : valeur que nos programmes n'utilisent jamais, pour
# distinguer une erreur trouvée par Valgrind d'un simple échec.
VALGRIND = valgrind --quiet --leak-check=full --show-leak-kinds=all \
           --errors-for-leak-kinds=all --error-exitcode=99

# Arrêt à la première erreur trouvée, pour que le test échoue.
SANITIZERS = -fsanitize=address,undefined -fno-sanitize-recover=all

# Un nouveau fichier de src/ s'ajoute ici (sauf main.c, absent des tests C).
SOURCES = src/lexer.c src/ast.c src/parser.c src/checker.c \
          src/diagnostic.c
OBJECTS = $(SOURCES:src/%.c=build/%.o)

all: build/azur

build/azur: build/main.o $(OBJECTS)
	$(CC) $^ -o $@

build/test_lexer: build/test_lexer.o $(OBJECTS)
	$(CC) $^ -o $@

# -MMD note les .h utilisés par chaque .c : modifier un .h recompile ce qu'il faut.
build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -MMD -c $< -o $@

build/%.o: tests/%.c | build
	$(CC) $(CFLAGS) -Isrc -MMD -c $< -o $@

build:
	mkdir -p build

test: build/azur build/test_lexer
	build/test_lexer
	tests/run_programs.sh build/azur
	tests/run_depth.sh build/azur

valgrind: build/azur build/test_lexer
	$(VALGRIND) build/test_lexer
	tests/run_programs.sh $(VALGRIND) build/azur
	tests/run_depth.sh $(VALGRIND) build/azur

# Compilé à part : les fichiers .o normaux ne contiennent pas ces vérifications.
asan: | build
	$(CC) $(CFLAGS) $(SANITIZERS) src/main.c $(SOURCES) -o build/azur_asan
	$(CC) $(CFLAGS) $(SANITIZERS) -Isrc tests/test_lexer.c $(SOURCES) -o build/test_lexer_asan
	build/test_lexer_asan
	tests/run_programs.sh build/azur_asan
	tests/run_depth.sh build/azur_asan

clean:
	rm -rf build

-include $(wildcard build/*.d)

.PHONY: all test valgrind asan clean
