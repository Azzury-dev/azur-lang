// Role: describe the program's tree, shared by all the following steps.
// Receives: the tokens chosen by the parser.
// Produces: nodes, to free with ast_free_program.
//
// Conventions:
// - A list (statements, arguments...) is chained by the next field.
// - A field that is useless for a kind of node stays NULL.
// - Tokens point into the source, which must stay in memory.
// - Fields marked [checker] are filled by the checker, those
//   marked [codegen] by the code generator and [modules] by modules.c.

#ifndef AZUR_AST_H
#define AZUR_AST_H

#include "lexer.h"
#include "types.h"

#include <stdbool.h>
#include <stdio.h>

// Functions the compiler knows, because they accept several types. The other
// provided functions are in prelude.azr.
typedef enum {
    BUILTIN_NONE,
    BUILTIN_PRINT,
    BUILTIN_INT,   // int(x): conversion
    BUILTIN_FLOAT, // float(n): conversion
    BUILTIN_STRING, // string(x): conversion
    BUILTIN_ERROR,  // error(message)
    BUILTIN_TYPE,   // type(x): name of the type held by an any
} Builtin;

// A variable declared by a local or a parameter. It is stored in the
// node that declares it, and all its uses point to it.
typedef struct Function Function;
typedef struct Variable Variable;
struct Variable {
    Token name;
    const Type *type;
    const Function *owner; // [checker] Function where it is, NULL for a file local.
    // [checker] The one the author declared. Differs from this one in an anonymous function
    // that captures it: see Capture.
    Variable *declared;
    bool is_global;     // Declared at the top of a file.
    bool is_counter;    // Counter of a for: not modifiable.
    bool is_not_nil;    // Of type T?, but surely not nil here.
                        // Only used during checking.
    bool is_assigned;   // Modified at least once after its declaration.
    bool is_function;   // Declared by local function: not modifiable.
    // [checker] Captured by an anonymous function and modified: all share the same box, so
    // any call can change it. When in doubt, true.
    bool is_shared;
    // For the ok variable of a pcall: the one that is not nil if ok is true, and the one
    // that is not nil if it is false. Only used during checking.
    Variable *not_nil_if_true;
    Variable *not_nil_if_false;
    int block_depth;    // Only used during checking.
    Variable *previous; // Visible variable declared just before, or NULL.
    bool is_lent;       // [codegen] Parameter whose caller keeps the object.
    void *storage;      // [codegen] Its slot in memory. void * and not an LLVM type,
                        // which must stay in codegen.c.
    void *box;          // [codegen] For is_shared: the counted object that holds the value.
    void *failure;      // [codegen] See failure_block.
};

// Maximum depth accepted by the parser. All the steps walk
// the tree with recursive functions: without a limit, a huge program
// would exhaust the stack and crash the compiler.
#define AST_MAX_DEPTH 1000

typedef enum {
    EXPRESSION_INTEGER,  // token: the integer, its value is token.int_value
    EXPRESSION_FLOAT,    // token: the number, its value is token.float_value
    EXPRESSION_STRING,   // token: the string, quotes included
    EXPRESSION_TEXT,     // token: the text with values; arguments (its pieces, in order)
    EXPRESSION_BOOLEAN,  // token: true or false
    EXPRESSION_NIL,      // token: nil
    EXPRESSION_VARIABLE, // token: the name
    EXPRESSION_UNARY,    // token: the operator; right
    EXPRESSION_BINARY,   // token: the operator; left and right
    EXPRESSION_CALL,     // token: the function name; arguments. For a value: left
    EXPRESSION_FUNCTION, // token: function; lambda. Or, from the checker, a function name
    EXPRESSION_METHOD_CALL, // token: the name; arguments (first the table before the :)
    EXPRESSION_TABLE,    // token: {; arguments (the values)
    EXPRESSION_FIELD,    // token: the field name; left (the table)
    EXPRESSION_INDEX,    // token: [; left (array or dictionary), right (index or key)
    EXPRESSION_CASE,     // token: the case name. In a match, the case written after "case".
                         // Elsewhere, from the checker, Shape.Circle(2.0): left (Shape.Circle,
                         // or Shape for a case without values); arguments
    EXPRESSION_OLD_VALUE, // In t[i] += 1, the value of t[i] before the change; place
    EXPRESSION_MISSING,  // A value that the parser expected and did not find. Never reaches
                         // codegen.c, since it comes with an error.
} ExpressionKind;

typedef struct Expression Expression;
struct Expression {
    ExpressionKind kind;
    Token token; // Also gives the position for error messages.
    Expression *left;
    Expression *right;
    Expression *arguments;
    Expression *next; // Next argument of the same call, or next value.
    Function *lambda; // For EXPRESSION_FUNCTION: the anonymous function written here.
    Token module; // For player.create: player. Otherwise length 0.
    // In a table, what comes before this value: name = or [key] =, or nothing.
    Token entry_name;
    Expression *entry_key;
    const Type *type;   // [checker]
    const Type *converted; // [checker] Type this value must take, or NULL. See
                           // ast_value_type.
    Variable *variable; // [checker] For EXPRESSION_VARIABLE.
    Builtin builtin;    // [checker] For EXPRESSION_CALL.
    // [checker] The one this node calls, unless builtin or value. For EXPRESSION_FUNCTION,
    // the one the author named.
    Function *function;
    const Field *field; // [checker] For EXPRESSION_FIELD.
    // [checker] For EXPRESSION_CASE: the case. For the Shape of Shape.Circle: what it names.
    Structure *structure;
    const Field *entry_field; // [checker] The one that entry_name designates.
    const Expression *place; // For EXPRESSION_OLD_VALUE. It belongs to the statement.
    int height;       // Levels under this node, to respect AST_MAX_DEPTH.
};

typedef enum {
    STATEMENT_LOCAL,  // token: the name; type, value, variable
    STATEMENT_PCALL,  // token: pcall; value (the protected call), variable and pcall_...
    STATEMENT_ASSIGN, // token: the first name; place, operator, value
    STATEMENT_CALL,   // token: the name; value is the call
    STATEMENT_IF,     // token: if or elseif; value (condition), body, else_body
    STATEMENT_WHILE,  // token: while; value (condition), body
    STATEMENT_FOR,    // token: the counter; value (start), limit, step, body
    STATEMENT_FOR_EACH, // token: pairs or ipairs; value (the table), body, variable, element
    STATEMENT_MATCH,  // token: match; value, body (its cases), else_token, else_body, collection
    STATEMENT_CASE,   // token: the case name; value (EXPRESSION_CASE), parameters, body
    STATEMENT_BREAK,  // token: break
    STATEMENT_CONTINUE, // token: continue
    STATEMENT_RETURN, // token: return; value, or NULL without a value
} StatementKind;

typedef struct Parameter Parameter;

// An elseif is an if placed alone in the else_body of the previous one: the following
// steps therefore have no special case to handle.
typedef struct Statement Statement;
struct Statement {
    StatementKind kind;
    Token token;
    Type *type; // NULL if the type is not written.
    Expression *place; // What is modified: a variable, a field or a slot.
    // = or, for x += v, +=. The value is then x + v, already built by the parser.
    Token operator;
    Expression *value;
    Expression *limit;
    Expression *step; // NULL if the step is not written: it is 1.
    Statement *body;
    Token else_token; // For a match: its else, or length 0. An else can be empty.
    Statement *else_body;
    Parameter *parameters; // The variables of a case, without a type.
    Statement *next;
    Variable variable; // [checker] The one declared by a local or a for, or the ok of a pcall.
    Variable pcall_result;  // A variable with no name was not requested by the author.
    Variable pcall_message;
    Variable element;    // Second variable of a for ... in, if it is written.
    // [checker] Hidden variable: the table that this for walks, or the value of this match.
    Variable collection;
};

struct Parameter {
    Token name;
    Type *type; // NULL if not written: allowed in an anonymous function.
    Parameter *next;
    Variable variable; // [checker]
};

// requires or ensures.
typedef struct Contract Contract;
struct Contract {
    Token keyword;
    Expression *condition;
    SourceText text; // The condition as it is written, for the message.
    Token start;     // Its first token, for the position.
    Contract *next;
};

typedef struct Module Module;

// A variable of an outer function used in an anonymous function. The value has its copy of the
// variable, or the same box if is_shared.
typedef struct Capture Capture;
struct Capture {
    Variable *outer; // The one of the function just around.
    Variable inner;  // The one the anonymous function uses.
    Capture *next;
};

struct Function {
    const Module *module; // File where it is written.
    bool is_exported;     // Usable from another file.
    Type *receiver; // For a method, the type before the dot. Otherwise NULL.
    Token name; // For an anonymous function: the function keyword, or the name after local.
    Token library; // For an extern function, its library. Otherwise length 0.
    Parameter *parameters;
    Type *return_type; // NULL if the function returns nothing.
    Contract *contracts;
    Variable result; // [checker] The returned value, seen by the ensures.
    Statement *body;
    Function *next;
    // Method of the library for any array {T} or dictionary {[K]: T}. It is never checked nor
    // translated: each receiver it meets gives an instance, a function like the others.
    bool is_generic;
    Token start; // For is_generic: where to read it again.
    bool has_lambda; // Contains an anonymous function.
    // For an anonymous function.
    bool guesses_result; // [checker] Its first return, not seen yet, will give return_type.
    Function *outer;   // [checker] Function where it is written, or NULL.
    Capture *captures; // [checker]
    Variable self;     // [checker] After local function f: f, seen from its body.
    const Type *type; // [checker] Seen by whoever calls it.
    bool is_checked; // [checker] Its body.
    bool is_called; // [checker] Avoids translating the whole library every time.
    void *code; // [codegen] The LLVM function.
    void *value; // [codegen] The object given when its name is used as a value.
};

// import "player" as player
typedef struct Import Import;
struct Import {
    Token path; // Quotes included.
    Token name; // The one after as.
    Module *module; // [modules]
    Import *next;
};

// A source file and what it declares.
struct Module {
    char *file;   // Its path, allocated.
    char *source;     // Its text, allocated: the tokens point into it.
    size_t length;    // Number of bytes of source.
    bool is_library;  // File provided by Azur: the prelude or import "std/...".
    bool is_prelude;  // Visible from all the others without import.
    char *package_folder; // [modules] If it comes from a package: pkg/NAME, allocated.
    bool is_loading;  // [modules] Not all its imports are loaded.
    Import *imports;
    Structure *structures;
    Function *functions;
    Statement *globals; // The locals at the top of the file.
    Module *next;
    void *file_name; // [codegen] The path, for runtime errors.
};

// Gives the content of a file, like read_file in files.h.
typedef char *SourceReader(void *context, const char *path, size_t *length);

// What azur lsp asks of the steps before codegen.c. All empty for the other commands.
typedef struct {
    // After an error, the next steps still run, to know what the rest of the file means. Only
    // the errors that azur check would give are kept.
    bool is_tolerant;
    SourceReader *read; // The text of the editor, perhaps not saved yet. Otherwise NULL.
    void *read_context;
    const char *cursor; // The name being written, in the source of the main file, or NULL.
    const Variable *visible; // [checker] The variables that cursor sees, chained by previous.
} EditorRequest;

typedef struct {
    Module *modules; // The prelude, the imported files, then the main file.
    const char *library; // Folder of prelude.azr and std, with its final /. Not owned.
    char *project_folder; // [modules] Where azur.toml is, allocated, or NULL.
    bool has_pcall; // [checker] An error can make functions return, instead of stopping.
    bool has_callbacks; // [checker] An extern function can call Azur functions.
    TypeList types; // All the types written in the program or inferred.
    EditorRequest editor;
} Program;

bool same_name(Token a, Token b);

// These functions never return NULL: if memory runs out, the
// compiler stops with a message.
Expression *ast_new_expression(ExpressionKind kind, Token token);
Statement *ast_new_statement(StatementKind kind, Token token);
Contract *ast_new_contract(Token keyword);
Parameter *ast_new_parameter(Token name, Type *type);
Function *ast_new_function(Token name);
bool ast_is_extern(const Function *function);
// Name of a function that a local declares: local function f.
bool ast_has_local_name(const Function *lambda);
Capture *ast_new_capture(Function *lambda, Variable *outer);
Structure *ast_new_structure(Token name);
Import *ast_new_import(Token path, Token name);
// Adds an empty module just before next, or at the end if next is NULL. The program
// will free file and source.
Module *ast_new_module(Program *program, char *file, char *source, Module *next);
Module *ast_main_module(const Program *program);
Field *ast_new_field(Token name, Type *type);

// For an expression not yet stored anywhere. NULL is allowed.
void ast_free_expression(Expression *expression);

// Type of the value of a checked expression, after its conversion if there is one.
const Type *ast_value_type(const Expression *expression);

// Accepts an incomplete tree, like that of a faulty program.
void ast_free_program(Program *program);

// Prints a complete tree. Each operation is in parentheses, to
// make priorities visible: 1 + 2 * 3 gives (1 + (2 * 3)).
void ast_print_module(const Module *module, FILE *output);
void ast_print_expression(const Expression *expression, FILE *output);

#endif
