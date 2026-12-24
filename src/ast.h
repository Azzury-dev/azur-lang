// Rôle : décrire l'arbre du programme, partagé par toutes les étapes suivantes.
// Reçoit : les jetons choisis par le parser.
// Produit : des nœuds, à libérer avec ast_free_program.
//
// Conventions :
// - Une liste (instructions, arguments...) est chaînée par le champ next.
// - Un champ inutile pour un genre de nœud reste à NULL.
// - Les jetons pointent dans le source, qui doit rester en mémoire.
// - Les champs marqués [checker] sont remplis par le vérificateur, ceux
//   marqués [codegen] par le générateur et [modules] par modules.c.

#ifndef AZUR_AST_H
#define AZUR_AST_H

#include "lexer.h"
#include "types.h"

#include <stdbool.h>
#include <stdio.h>

// Fonctions que le compilateur connaît, car elles acceptent plusieurs types. Les autres
// fonctions fournies sont dans prelude.azr.
typedef enum {
    BUILTIN_NONE,
    BUILTIN_PRINT,
    BUILTIN_INT,   // int(x) : conversion
    BUILTIN_FLOAT, // float(n) : conversion
    BUILTIN_STRING, // string(x) : conversion
    BUILTIN_ERROR,  // error(message)
    BUILTIN_TYPE,   // type(x) : nom du type que contient un any
} Builtin;

// Une variable déclarée par un local ou un paramètre. Elle est rangée dans le
// nœud qui la déclare, et toutes ses utilisations pointent vers elle.
typedef struct Variable Variable;
struct Variable {
    Token name;
    const Type *type;
    bool is_global;     // Déclarée en haut d'un fichier.
    bool is_counter;    // Compteur d'un for : non modifiable.
    bool is_not_nil;    // De type T?, mais qui ne vaut sûrement pas nil ici.
                        // Sert seulement pendant la vérification.
    bool is_assigned;   // Modifiée au moins une fois après sa déclaration.
    // Pour la variable ok d'un pcall : celle qui n'est pas nil si ok est vrai, et celle
    // qui ne l'est pas s'il est faux. Servent seulement pendant la vérification.
    Variable *not_nil_if_true;
    Variable *not_nil_if_false;
    int block_depth;    // Sert seulement pendant la vérification.
    Variable *previous; // Variable visible déclarée juste avant, ou NULL.
    bool is_lent;       // [codegen] Paramètre dont l'appelant garde l'objet.
    void *storage;      // [codegen] Sa case en mémoire. void * et non un type de
                        // LLVM, qui doit rester dans codegen.c.
    void *failure;      // [codegen] Voir failure_block.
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
    EXPRESSION_NIL,      // token : nil
    EXPRESSION_VARIABLE, // token : le nom
    EXPRESSION_UNARY,    // token : l'opérateur ; right
    EXPRESSION_BINARY,   // token : l'opérateur ; left et right
    EXPRESSION_CALL,     // token : le nom de la fonction ; arguments
    EXPRESSION_METHOD_CALL, // token : le nom ; arguments (d'abord la table avant :)
    EXPRESSION_TABLE,    // token : { ; arguments (les valeurs)
    EXPRESSION_FIELD,    // token : le nom du champ ; left (la table)
    EXPRESSION_INDEX,    // token : [ ; left (tableau ou dictionnaire), right (indice ou clé)
} ExpressionKind;

typedef struct Function Function;
typedef struct Expression Expression;
struct Expression {
    ExpressionKind kind;
    Token token; // Donne aussi la position pour les messages d'erreur.
    Expression *left;
    Expression *right;
    Expression *arguments;
    Expression *next; // Argument suivant du même appel, ou valeur suivante.
    Token module; // Pour l'appel joueur.creer() : joueur. Sinon longueur 0.
    // Dans une table, ce qui précède cette valeur : nom = ou [clé] =, ou rien.
    Token entry_name;
    Expression *entry_key;
    const Type *type;   // [checker]
    const Type *converted; // [checker] Type que doit prendre cette valeur, ou NULL. Voir
                           // ast_value_type.
    Variable *variable; // [checker] Pour EXPRESSION_VARIABLE.
    Builtin builtin;    // [checker] Pour EXPRESSION_CALL.
    const Function *function; // [checker] Celle qu'appelle ce nœud, sauf si builtin.
    const Field *field; // [checker] Pour EXPRESSION_FIELD.
    const Field *entry_field; // [checker] Celui que désigne entry_name.
    int height;       // Niveaux sous ce nœud, pour respecter AST_MAX_DEPTH.
};

typedef enum {
    STATEMENT_LOCAL,  // token : le nom ; type, value, variable
    STATEMENT_PCALL,  // token : pcall ; value (l'appel protégé), variable et pcall_...
    STATEMENT_ASSIGN, // token : le premier nom ; place, value
    STATEMENT_CALL,   // token : le nom ; value est l'appel
    STATEMENT_IF,     // token : if ou elseif ; value (condition), body, else_body
    STATEMENT_WHILE,  // token : while ; value (condition), body
    STATEMENT_FOR,    // token : le compteur ; value (début), limit, step, body
    STATEMENT_FOR_EACH, // token : pairs ou ipairs ; value (la table), body, variable, element
    STATEMENT_BREAK,  // token : break
    STATEMENT_RETURN, // token : return ; value, ou NULL sans valeur
} StatementKind;

// Un elseif est un if placé seul dans le else_body du précédent : les étapes
// suivantes n'ont donc aucun cas particulier à prévoir.
typedef struct Statement Statement;
struct Statement {
    StatementKind kind;
    Token token;
    Type *type; // NULL si le type n'est pas écrit.
    Expression *place; // Ce qui est modifié : une variable, un champ ou une case.
    Expression *value;
    Expression *limit;
    Expression *step; // NULL si le pas n'est pas écrit : il vaut 1.
    Statement *body;
    Statement *else_body;
    Statement *next;
    Variable variable; // [checker] Celle que déclare un local ou un for, ou le ok d'un pcall.
    Variable pcall_result;  // Une variable sans nom n'est pas demandée par l'auteur.
    Variable pcall_message;
    Variable element;    // Deuxième variable d'un for ... in, si elle est écrite.
    Variable collection; // [checker] Variable cachée : la table que parcourt ce for.
};

typedef struct Parameter Parameter;
struct Parameter {
    Token name;
    Type *type;
    Parameter *next;
    Variable variable; // [checker]
};

// requires ou ensures.
typedef struct Contract Contract;
struct Contract {
    Token keyword;
    Expression *condition;
    SourceText text; // La condition telle qu'elle est écrite, pour le message.
    Token start;     // Son premier jeton, pour la position.
    Contract *next;
};

typedef struct Module Module;

struct Function {
    const Module *module; // Fichier où elle est écrite.
    bool is_exported;     // Utilisable depuis un autre fichier.
    Type *receiver; // Pour une méthode, le type avant le point. Sinon NULL.
    Token name;
    Token library; // Pour une fonction extern, sa bibliothèque. Sinon longueur 0.
    Parameter *parameters;
    Type *return_type; // NULL si la fonction ne renvoie rien.
    Contract *contracts;
    Variable result; // [checker] La valeur renvoyée, vue par les ensures.
    Statement *body;
    Function *next;
    bool is_called; // [checker] Évite de traduire tout le prélude à chaque fois.
    void *code; // [codegen] La fonction LLVM.
};

// import "joueur" as joueur
typedef struct Import Import;
struct Import {
    Token path; // Guillemets compris.
    Token name; // Celui qui suit as.
    Module *module; // [modules]
    Import *next;
};

// Un fichier source et ce qu'il déclare.
struct Module {
    char *file;   // Son chemin, alloué.
    char *source;     // Son texte, alloué : les jetons pointent dedans.
    size_t length;    // Nombre d'octets de source.
    bool is_prelude;  // Fichier fourni par Azur, visible depuis tous les autres.
    bool is_loading;  // [modules] Ses imports ne sont pas tous chargés.
    Import *imports;
    Structure *structures;
    Function *functions;
    Statement *globals; // Les local en haut du fichier.
    Module *next;
    void *file_name; // [codegen] Le chemin, pour les erreurs à l'exécution.
};

typedef struct {
    Module *modules; // Le prélude, les fichiers importés, puis le fichier principal.
    bool has_pcall; // [checker] Un pcall est écrit quelque part.
    TypeList types; // Tous les types écrits dans le programme ou déduits.
} Program;

// Ces fonctions ne renvoient jamais NULL : si la mémoire manque, le
// compilateur s'arrête avec un message.
Expression *ast_new_expression(ExpressionKind kind, Token token);
Statement *ast_new_statement(StatementKind kind, Token token);
Contract *ast_new_contract(Token keyword);
Parameter *ast_new_parameter(Token name, Type *type);
Function *ast_new_function(Token name);
bool ast_is_extern(const Function *function);
Structure *ast_new_structure(Token name);
Import *ast_new_import(Token path, Token name);
// Ajoute un module vide juste avant next, ou à la fin si next est NULL. Le programme
// libérera file et source.
Module *ast_new_module(Program *program, char *file, char *source, Module *next);
Module *ast_main_module(const Program *program);
Field *ast_new_field(Token name, Type *type);

// Pour une expression qui n'est encore rangée nulle part. NULL est permis.
void ast_free_expression(Expression *expression);

// Type de la valeur d'une expression vérifiée, après sa conversion s'il y en a une.
const Type *ast_value_type(const Expression *expression);

// Accepte un arbre incomplet, comme celui d'un programme fautif.
void ast_free_program(Program *program);

// Affiche un arbre complet. Chaque opération est entre parenthèses, pour
// rendre les priorités visibles : 1 + 2 * 3 donne (1 + (2 * 3)).
void ast_print_module(const Module *module, FILE *output);
void ast_print_expression(const Expression *expression, FILE *output);

#endif
