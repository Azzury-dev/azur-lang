// Rôle : décrire l'arbre du programme, partagé par toutes les étapes suivantes.
// Reçoit : les jetons choisis par le parser.
// Produit : des nœuds, à libérer avec ast_free_program.
//
// Conventions :
// - Une liste (instructions, arguments...) est chaînée par le champ next.
// - Un champ inutile pour un genre de nœud reste à NULL.
// - Les jetons pointent dans le source, qui doit rester en mémoire.
// - Les champs marqués [checker] sont remplis par le vérificateur, ceux
//   marqués [codegen] par le générateur.

#ifndef AZUR_AST_H
#define AZUR_AST_H

#include "lexer.h"

#include <stdbool.h>
#include <stdio.h>

typedef enum {
    TYPE_UNKNOWN, // Pas encore vérifié, ou fautif et déjà signalé.
    TYPE_NOTHING, // Résultat d'une fonction sans type de retour.
    TYPE_INT,
    TYPE_FLOAT,
    TYPE_BOOL,
    TYPE_STRING,
} Type;

// Fonctions fournies par Azur.
typedef enum {
    BUILTIN_NONE,
    BUILTIN_PRINT,
    BUILTIN_INT,   // int(x) : conversion
    BUILTIN_FLOAT, // float(n) : conversion
    BUILTIN_STRING, // string(x) : conversion
} Builtin;

// Une variable déclarée par un local ou un paramètre. Elle est rangée dans le
// nœud qui la déclare, et toutes ses utilisations pointent vers elle.
typedef struct Variable Variable;
struct Variable {
    Token name;
    Type type;
    bool is_counter;    // Compteur d'un for : non modifiable.
    bool is_assigned;   // Modifiée au moins une fois après sa déclaration.
    int block_depth;    // Sert seulement pendant la vérification.
    Variable *previous; // Variable visible déclarée juste avant, ou NULL.
    bool is_lent;       // [codegen] Paramètre dont l'appelant garde l'objet.
    void *storage;      // [codegen] Sa case en mémoire. void * et non un type de
                        // LLVM, qui doit rester dans codegen.c.
};

// Profondeur maximale acceptée par le parser. Toutes les étapes parcourent
// l'arbre avec des fonctions récursives : sans limite, un programme énorme
// épuiserait la pile et ferait planter le compilateur.
#define AST_MAX_DEPTH 1000

typedef enum {
    EXPRESSION_INTEGER,  // token : l'entier, sa valeur est token.int_value
    EXPRESSION_FLOAT,    // token : le nombre, sa valeur est token.float_value
    EXPRESSION_STRING,   // token : le texte, guillemets compris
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
    Type type;          // [checker]
    Variable *variable; // [checker] Pour EXPRESSION_VARIABLE.
    Builtin builtin;    // [checker] Pour EXPRESSION_CALL.
    int height;       // Niveaux sous ce nœud, pour respecter AST_MAX_DEPTH.
};

typedef enum {
    STATEMENT_LOCAL,  // token : le nom ; has_type, type_name, value, variable
    STATEMENT_ASSIGN, // token : le nom ; value, target
    STATEMENT_CALL,   // token : le nom ; value est l'appel
    STATEMENT_IF,     // token : if ou elseif ; value (condition), body, else_body
    STATEMENT_WHILE,  // token : while ; value (condition), body
    STATEMENT_FOR,    // token : le compteur ; value (début), limit, step, body
    STATEMENT_BREAK,  // token : break
    STATEMENT_RETURN, // token : return ; value, ou NULL sans valeur
} StatementKind;

// Un elseif est un if placé seul dans le else_body du précédent : les étapes
// suivantes n'ont donc aucun cas particulier à prévoir.
typedef struct Statement Statement;
struct Statement {
    StatementKind kind;
    Token token;
    bool has_type;
    Token type_name;
    Expression *value;
    Expression *limit;
    Expression *step; // NULL si le pas n'est pas écrit : il vaut 1.
    Statement *body;
    Statement *else_body;
    Statement *next;
    Variable variable; // [checker] Celle que déclare un local ou un for.
    Variable *target;  // [checker] Celle que modifie une affectation.
};

typedef struct Parameter Parameter;
struct Parameter {
    Token name;
    Token type_name;
    Parameter *next;
    Variable variable; // [checker]
};

typedef struct Function Function;
struct Function {
    Token name;
    Parameter *parameters;
    bool has_return_type;
    Token return_type_name;
    Statement *body;
    Function *next;
    Type return_type; // [checker] TYPE_NOTHING sans type de retour.
};

typedef struct {
    Function *functions;
} Program;

// Ces fonctions ne renvoient jamais NULL : si la mémoire manque, le
// compilateur s'arrête avec un message.
Expression *ast_new_expression(ExpressionKind kind, Token token);
Statement *ast_new_statement(StatementKind kind, Token token);
Parameter *ast_new_parameter(Token name, Token type_name);
Function *ast_new_function(Token name);

// Accepte un arbre incomplet, comme celui d'un programme fautif.
void ast_free_program(Program *program);

// Affiche un arbre complet. Chaque opération est entre parenthèses, pour
// rendre les priorités visibles : 1 + 2 * 3 donne (1 + (2 * 3)).
void ast_print_program(const Program *program, FILE *output);
void ast_print_expression(const Expression *expression, FILE *output);

// Nom d'un type tel qu'on l'écrit en Azur.
const char *ast_type_name(Type type);

#endif
