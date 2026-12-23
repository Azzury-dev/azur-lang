// Rôle : décrire l'arbre du programme, partagé par toutes les étapes suivantes.
// Reçoit : les jetons choisis par le parser.
// Produit : des nœuds, à libérer avec ast_free_program.
//
// Conventions :
// - Une liste (instructions, arguments...) est chaînée par le champ next.
// - Un champ inutile pour un genre de nœud reste à NULL.
// - Les jetons pointent dans le source, qui doit rester en mémoire.

#ifndef AZUR_AST_H
#define AZUR_AST_H

#include "lexer.h"

#include <stdbool.h>
#include <stdio.h>

// Profondeur maximale acceptée par le parser. Toutes les étapes parcourent
// l'arbre avec des fonctions récursives : sans limite, un programme énorme
// épuiserait la pile et ferait planter le compilateur.
#define AST_MAX_DEPTH 1000

typedef enum {
    EXPRESSION_INTEGER,  // token : l'entier, sa valeur est token.int_value
    EXPRESSION_BOOLEAN,  // token : true ou false
    EXPRESSION_VARIABLE, // token : le nom
    EXPRESSION_UNARY,    // token : l'opérateur ; right
    EXPRESSION_BINARY,   // token : l'opérateur ; left et right
    EXPRESSION_CALL,     // token : le nom de la fonction ; arguments
} ExpressionKind;

typedef struct Expression Expression;
struct Expression {
    ExpressionKind kind;
    Token token; // Donne aussi la position pour les messages d'erreur.
    Expression *left;
    Expression *right;
    Expression *arguments;
    Expression *next; // Argument suivant du même appel.
    int height;       // Niveaux sous ce nœud, pour respecter AST_MAX_DEPTH.
};

typedef enum {
    STATEMENT_LOCAL,  // token : le nom ; has_type, type, value
    STATEMENT_ASSIGN, // token : le nom ; value
    STATEMENT_CALL,   // token : le nom ; value est l'appel
    STATEMENT_IF,     // token : if ou elseif ; value (condition), body, else_body
    STATEMENT_WHILE,  // token : while ; value (condition), body
    STATEMENT_RETURN, // token : return ; value, ou NULL sans valeur
} StatementKind;

// Un elseif est un if placé seul dans le else_body du précédent : les étapes
// suivantes n'ont donc aucun cas particulier à prévoir.
typedef struct Statement Statement;
struct Statement {
    StatementKind kind;
    Token token;
    bool has_type;
    Token type;
    Expression *value;
    Statement *body;
    Statement *else_body;
    Statement *next;
};

typedef struct Parameter Parameter;
struct Parameter {
    Token name;
    Token type;
    Parameter *next;
};

typedef struct Function Function;
struct Function {
    Token name;
    Parameter *parameters;
    bool has_return_type;
    Token return_type;
    Statement *body;
    Function *next;
};

typedef struct {
    Function *functions;
} Program;

// Ces fonctions ne renvoient jamais NULL : si la mémoire manque, le
// compilateur s'arrête avec un message.
Expression *ast_new_expression(ExpressionKind kind, Token token);
Statement *ast_new_statement(StatementKind kind, Token token);
Parameter *ast_new_parameter(Token name, Token type);
Function *ast_new_function(Token name);

// Accepte un arbre incomplet, comme celui d'un programme fautif.
void ast_free_program(Program *program);

// Affiche un arbre complet. Chaque opération est entre parenthèses, pour
// rendre les priorités visibles : 1 + 2 * 3 donne (1 + (2 * 3)).
void ast_print_program(const Program *program, FILE *output);

#endif
