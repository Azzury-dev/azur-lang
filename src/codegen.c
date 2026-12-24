// Rôle : quatrième étape, traduire l'arbre en code machine avec LLVM.
// Reçoit : un programme accepté par le vérificateur.
// Produit : un fichier objet, ou le code LLVM sous forme de texte.
//
// LLVM range le code dans des blocs : des suites d'instructions sans saut, que
// termine un branchement ou un return. Le « builder » ajoute chaque nouvelle
// instruction à la fin du bloc courant. if, while, and, or et les contrôles
// d'erreur créent donc des blocs, puis déplacent le builder.
//
// Chaque variable a une case en mémoire, lue et écrite à chaque utilisation.
// C'est simple, et l'optimiseur en fait ensuite des registres.
//
// Mémoire : un string ou une table est un objet compté. Son compteur donne le nombre d'endroits
// qui le possèdent, et il est libéré à zéro. Trois règles suffisent :
// 1. Lire une variable de la fonction prête son objet : on ne touche pas au compteur, car
//    elle ne peut pas changer pendant le calcul d'une expression.
// 2. Toute autre expression donne un objet possédé : celui qui l'utilise doit le
//    ranger ou le libérer. generate_operand et release_operand s'en chargent. Un
//    champ, une case ou un local de fichier est aussi prêté si rien ne peut le modifier avant son
//    utilisation.
// 3. Ranger ou renvoyer un objet demande de le posséder (generate_owned). Une
//    variable libère le sien à la fin de son bloc, un return ou un break compris.
// Les arguments d'une fonction lui sont prêtés pendant l'appel.

#include "codegen.h"

#include "memory.h"

#include <llvm-c/Analysis.h>
#include <llvm-c/Core.h>
#include <llvm-c/Error.h>
#include <llvm-c/Target.h>
#include <llvm-c/TargetMachine.h>
#include <llvm-c/Transforms/PassBuilder.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Objet possédé le temps d'un calcul, sans être encore dans une variable.
typedef struct Held Held;
struct Held {
    LLVMValueRef object;
    Held *previous;
    LLVMBasicBlockRef failure; // Voir failure_block.
};

typedef struct {
    LLVMContextRef context;
    LLVMModuleRef module; // Tout le code du programme.
    LLVMBuilderRef builder;
    LLVMTypeRef int_type;
    LLVMTypeRef float_type;
    LLVMTypeRef c_int_type;
    LLVMTypeRef bool_type;
    LLVMTypeRef nothing_type;
    LLVMTypeRef object_type; // Adresse d'un objet compté.
    LLVMTypeRef array_layout; // Array dans runtime.c.
    LLVMTypeRef dictionary_layout; // Début de Dictionary dans runtime.c.
    LLVMValueRef function;  // Fonction en cours de traduction.
    Function *source;       // La même dans l'arbre.
    bool checks_contracts;  // Faux avec --release.
    LLVMBasicBlockRef loop_end; // Où va un break. NULL hors d'une boucle.
    Variable *variables;        // Variables visibles, la plus récente en premier.
    Variable *loop_variables;   // Celles qui restent visibles après un break.
    Held *held;                 // Objets possédés par le calcul en cours.
    LLVMBasicBlockRef failure;  // Bloc de failure_block qui revient à l'appelante.
    bool has_pcall;             // Le programme contient au moins un pcall.
    LLVMValueRef file_name; // Pour les erreurs à l'exécution.
    // Fonctions de runtime.c.
    LLVMValueRef print_int;
    LLVMValueRef print_float;
    LLVMValueRef print_bool;
    LLVMValueRef print_string;
    LLVMValueRef string_from_int;
    LLVMValueRef string_from_float;
    LLVMValueRef string_from_bool;
    LLVMValueRef string_length;
    LLVMValueRef string_equal;
    LLVMValueRef string_from_c;
    LLVMValueRef concatenate;
    LLVMValueRef retain; // Écrites par generate_counting.
    LLVMValueRef release;
    LLVMValueRef destroy;
    LLVMValueRef cold_release; // Fait comme release, sans être recopiée.
    LLVMValueRef drop;
    LLVMValueRef weak_from;
    LLVMValueRef weak_target;
    LLVMValueRef forget_target;
    LLVMValueRef new_object;
    LLVMValueRef new_array;
    LLVMValueRef array_append;
    LLVMValueRef array_remove;
    LLVMValueRef new_dictionary;
    LLVMValueRef dictionary_find;
    LLVMValueRef dictionary_add;
    LLVMValueRef dictionary_remove;
    LLVMValueRef dictionary_next;
    LLVMValueRef added_key_error;
    LLVMValueRef set_any;
    LLVMValueRef any_from_int;
    LLVMValueRef any_from_float;
    LLVMValueRef any_from_bool;
    LLVMValueRef any_from_string;
    LLVMValueRef any_from_table;
    LLVMValueRef any_from_key;
    LLVMValueRef any_to_int;
    LLVMValueRef any_to_float;
    LLVMValueRef any_to_bool;
    LLVMValueRef any_to_string;
    LLVMValueRef any_to_table;
    LLVMValueRef any_length;
    LLVMValueRef any_check_key;
    LLVMValueRef any_is_string;
    LLVMValueRef any_key;
    LLVMValueRef any_equal;
    LLVMValueRef any_type;
    LLVMValueRef string_from_any;
    LLVMValueRef print_any;
    LLVMValueRef overflow_error;
    LLVMValueRef division_error;
    LLVMValueRef step_error;
    LLVMValueRef conversion_error;
    LLVMValueRef outside_error;
    LLVMValueRef c_int_error;
    LLVMValueRef user_error;
    LLVMValueRef contract_error;
    LLVMValueRef has_failed; // Variable de runtime.c, vraie pendant une erreur.
    LLVMValueRef begin_pcall;
    LLVMValueRef end_pcall;
} Codegen;

// --- Outils ---

// Vrai pour les types représentés par l'adresse d'un objet compté.
static bool is_counted(const Type *type) {
    if (type->kind == TYPE_OPTIONAL) {
        return is_counted(type->element);
    }
    return type->kind == TYPE_STRING || type->kind == TYPE_STRUCT ||
           type->kind == TYPE_ARRAY || type->kind == TYPE_DICTIONARY ||
           type->kind == TYPE_ANY;
}

// Un T? compté est l'adresse de l'objet, ou l'adresse nulle pour nil. Les autres ont
// besoin d'un bool à côté de la valeur : vrai si elle existe.
static LLVMTypeRef optional_type(const Codegen *codegen, LLVMTypeRef element) {
    LLVMTypeRef types[] = {codegen->bool_type, element};
    return LLVMStructTypeInContext(codegen->context, types, 2, false);
}

static LLVMTypeRef llvm_type(const Codegen *codegen, const Type *type) {
    switch (type->kind) {
    case TYPE_INT:
        return codegen->int_type;
    case TYPE_FLOAT:
        return codegen->float_type;
    case TYPE_BOOL:
        return codegen->bool_type;
    case TYPE_STRING:
    case TYPE_STRUCT:
    case TYPE_ARRAY:
    case TYPE_DICTIONARY:
    case TYPE_ANY:
        return codegen->object_type;
    case TYPE_OPTIONAL:
        return is_counted(type)
                   ? codegen->object_type
                   : optional_type(codegen, llvm_type(codegen, type->element));
    case TYPE_NIL:
    case TYPE_C_STRING:
        return codegen->object_type;
    case TYPE_C_INT:
        return codegen->c_int_type;
    case TYPE_NOTHING:
        break;
    case TYPE_NAMED:
    case TYPE_UNKNOWN: // Impossibles après le vérificateur.
        break;
    }
    return codegen->nothing_type;
}

static LLVMValueRef int_constant(const Codegen *codegen, int64_t value) {
    return LLVMConstInt(codegen->int_type, (unsigned long long)value, true);
}

static LLVMBasicBlockRef new_block(const Codegen *codegen, const char *name) {
    return LLVMAppendBasicBlockInContext(codegen->context, codegen->function, name);
}

static void continue_in(const Codegen *codegen, LLVMBasicBlockRef block) {
    LLVMPositionBuilderAtEnd(codegen->builder, block);
}

static LLVMBasicBlockRef current_block(const Codegen *codegen) {
    return LLVMGetInsertBlock(codegen->builder);
}

// Vrai si le bloc courant finit déjà par un return ou un saut. LLVM refuse
// toute instruction après.
static bool block_is_finished(const Codegen *codegen) {
    return LLVMGetBasicBlockTerminator(current_block(codegen)) != NULL;
}

static LLVMValueRef call_function(const Codegen *codegen, LLVMValueRef function,
                                  LLVMValueRef *arguments, unsigned count) {
    // Pour une fonction sans résultat, LLVM ignore ce nom vide.
    return LLVMBuildCall2(codegen->builder, LLVMGlobalGetValueType(function),
                          function, arguments, count, "");
}

// --- Comptage de références ---

static void retain(const Codegen *codegen, LLVMValueRef object) {
    call_function(codegen, codegen->retain, &object, 1);
}

static void release(const Codegen *codegen, LLVMValueRef object) {
    call_function(codegen, codegen->release, &object, 1);
}

// Commence une fonction qui ajoute change au compteur d'un objet, s'il en a un : ni nil, ni
// texte constant. Laisse le builder après l'addition, dont le résultat est renvoyé dans
// count. Le bloc rendu est celui de la sortie, encore vide.
static LLVMBasicBlockRef begin_counting(Codegen *codegen, const char *name, int64_t change,
                                        LLVMValueRef *count) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMTypeRef type =
        LLVMFunctionType(codegen->nothing_type, &codegen->object_type, 1, false);
    codegen->function = LLVMAddFunction(codegen->module, name, type);
    LLVMSetLinkage(codegen->function, LLVMInternalLinkage);
    const char *inlined = "alwaysinline"; // Un appel coûterait plus que l'addition.
    unsigned kind = LLVMGetEnumAttributeKindForName(inlined, strlen(inlined));
    LLVMAddAttributeAtIndex(codegen->function, LLVMAttributeFunctionIndex,
                            LLVMCreateEnumAttribute(codegen->context, kind, 0));

    LLVMValueRef object = LLVMGetParam(codegen->function, 0);
    LLVMBasicBlockRef entry = new_block(codegen, "entry");
    LLVMBasicBlockRef not_nil = new_block(codegen, "not_nil");
    LLVMBasicBlockRef counted = new_block(codegen, "counted");
    LLVMBasicBlockRef end = new_block(codegen, "end");
    continue_in(codegen, entry);
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, object, "is_nil"), end, not_nil);

    // Le compteur est au tout début de l'objet : ils ont la même adresse.
    continue_in(codegen, not_nil);
    LLVMValueRef old = LLVMBuildLoad2(builder, codegen->int_type, object, "references");
    LLVMValueRef is_constant =
        LLVMBuildICmp(builder, LLVMIntSLT, old, int_constant(codegen, 0), "is_constant");
    LLVMBuildCondBr(builder, is_constant, end, counted);

    continue_in(codegen, counted);
    *count = LLVMBuildAdd(builder, old, int_constant(codegen, change), "references");
    LLVMBuildStore(builder, *count, object);
    return end;
}

// Écrit retain et release en LLVM plutôt que dans runtime.c : ce sont les fonctions les plus
// appelées de toutes, et LLVM peut ainsi les recopier là où elles servent.
static void generate_counting(Codegen *codegen) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef count;
    LLVMBasicBlockRef end = begin_counting(codegen, ".retain", 1, &count);
    LLVMBuildBr(builder, end);
    continue_in(codegen, end);
    LLVMBuildRetVoid(builder);
    codegen->retain = codegen->function;

    end = begin_counting(codegen, ".release", -1, &count);
    LLVMBasicBlockRef dead = new_block(codegen, "dead");
    LLVMValueRef is_dead =
        LLVMBuildICmp(builder, LLVMIntEQ, count, int_constant(codegen, 0), "is_dead");
    LLVMBuildCondBr(builder, is_dead, dead, end);
    continue_in(codegen, dead);
    LLVMValueRef object = LLVMGetParam(codegen->function, 0);
    call_function(codegen, codegen->destroy, &object, 1);
    LLVMBuildBr(builder, end);
    continue_in(codegen, end);
    LLVMBuildRetVoid(builder);
    codegen->release = codegen->function;
}

// Vrai si cette valeur devient un any, ou l'inverse : cela crée un nouvel objet, ou en
// extrait un.
static bool converts_any(const Expression *expression) {
    return expression->converted != NULL && (expression->converted->kind == TYPE_ANY ||
                                             expression->type->kind == TYPE_ANY);
}

// Règle 1 : seule la lecture d'une variable de la fonction prête toujours son objet. Un
// local de fichier peut être modifié par toute fonction appelée.
static bool reads_variable(const Expression *expression) {
    return expression->kind == EXPRESSION_VARIABLE && !expression->variable->is_global &&
           !converts_any(expression);
}

// Libère les objets des variables déclarées depuis outer, qui reste intacte. NULL
// désigne toutes celles de la fonction. La liste continue avec les locaux de fichier, qui
// vivent jusqu'à la fin du programme.
static void release_variables(const Codegen *codegen, const Variable *outer) {
    for (const Variable *variable = codegen->variables;
         variable != outer && !variable->is_global; variable = variable->previous) {
        if (is_counted(variable->type) && !variable->is_lent) {
            LLVMValueRef object = LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                                 variable->storage, "object");
            release(codegen, object);
        }
    }
}

// À appeler pour tout objet possédé pendant que du code qui peut échouer s'exécute : une
// erreur le rendra. Chaque hold a son let_go, dans l'ordre inverse.
static void hold(Codegen *codegen, LLVMValueRef object) {
    Held *held = allocate(sizeof(Held));
    held->object = object;
    held->previous = codegen->held;
    codegen->held = held;
}

static void let_go(Codegen *codegen) {
    Held *held = codegen->held;
    codegen->held = held->previous;
    free(held);
}

// Range value, que l'on possède, à la place de l'ancienne valeur.
static void replace_value(Codegen *codegen, const Type *type, LLVMValueRef address,
                          LLVMValueRef value) {
    if (!is_counted(type)) {
        LLVMBuildStore(codegen->builder, value, address);
        return;
    }
    LLVMValueRef old = LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                      address, "old");
    LLVMBuildStore(codegen->builder, value, address);
    release(codegen, old);
}

// Texte du C, terminé par un '\0', pour les fonctions de runtime.c.
static LLVMValueRef c_text_constant(Codegen *codegen, const char *text) {
    LLVMValueRef bytes =
        LLVMConstStringInContext2(codegen->context, text, strlen(text), false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(bytes), ".c_text");
    LLVMSetInitializer(global, bytes);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

// --- Structs ---

// En mémoire, une struct commence comme Object dans runtime.c : le compteur et la
// fonction destroy. Ses champs viennent ensuite, après le champ caché weak (WeakTarget) si
// un champ weak peut la désigner.
#define HEADER_FIELDS 2
#define WEAK_FIELD HEADER_FIELDS

static unsigned first_field(const Structure *structure) {
    return structure->has_weak_users ? HEADER_FIELDS + 1 : HEADER_FIELDS;
}

static LLVMValueRef field_address(const Codegen *codegen, const Structure *structure,
                                  LLVMValueRef object, const Field *field) {
    return LLVMBuildStructGEP2(codegen->builder, structure->layout, object,
                               first_field(structure) + field->index, "field");
}

static LLVMTypeRef struct_layout(const Codegen *codegen, const Structure *structure) {
    unsigned count = first_field(structure);
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        count++;
    }
    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    types[0] = codegen->int_type;
    types[1] = codegen->object_type;
    if (structure->has_weak_users) {
        types[WEAK_FIELD] = codegen->object_type;
    }
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        types[first_field(structure) + field->index] = llvm_type(codegen, field->type);
    }
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, types, count, false);
    free(types);
    return layout;
}

static bool needs_destroy(const Structure *structure) {
    if (structure->has_weak_users) {
        return true;
    }
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (is_counted(field->type)) {
            return true;
        }
    }
    return false;
}

// Crée la fonction qui rend les objets des champs, du type Destroy de runtime.c :
// void destroy(Object *object, Object **dead).
static LLVMValueRef create_destroy(Codegen *codegen, const Structure *structure) {
    LLVMTypeRef parameters[] = {codegen->object_type, codegen->object_type};
    LLVMTypeRef type = LLVMFunctionType(codegen->nothing_type, parameters, 2, false);
    LLVMValueRef function = LLVMAddFunction(codegen->module, ".destroy", type);
    LLVMSetLinkage(function, LLVMInternalLinkage);

    codegen->function = function;
    continue_in(codegen, new_block(codegen, "entry"));
    for (const Field *field = structure->fields; field != NULL; field = field->next) {
        if (is_counted(field->type)) {
            LLVMValueRef address =
                field_address(codegen, structure, LLVMGetParam(function, 0), field);
            LLVMValueRef object = LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                                 address, "object");
            LLVMValueRef arguments[] = {object, LLVMGetParam(function, 1)};
            call_function(codegen, codegen->drop, arguments, 2);
        }
    }
    if (structure->has_weak_users) {
        LLVMValueRef arguments[] = {LLVMGetParam(function, 0), LLVMGetParam(function, 1)};
        call_function(codegen, codegen->forget_target, arguments, 2);
    }
    LLVMBuildRetVoid(codegen->builder);
    return function;
}

static void declare_structure(Codegen *codegen, Structure *structure) {
    structure->layout = struct_layout(codegen, structure);
    structure->destroy =
        needs_destroy(structure) ? create_destroy(codegen, structure) : NULL;
}

// --- Fonctions du programme ---

// Le préfixe évite tout conflit dans l'exécutable : une fonction Azur nommée
// malloc y devient azur_fn_malloc. runtime.c utilise azur_rt_.
#define FUNCTION_PREFIX "azur_fn_"

// Par exemple azur_fn_main, ou azur_fn_Joueur.soigner pour une méthode : le point
// empêche de la confondre avec une fonction. Une fonction extern garde son nom C.
// L'appelant doit libérer le résultat.
static char *binary_name(const Function *function) {
    const char *prefix = ast_is_extern(function) ? "" : FUNCTION_PREFIX;
    bool is_method = function->receiver != NULL;
    const char *type = is_method ? function->receiver->name : "";
    size_t size = strlen(prefix) + strlen(type) + 1 + function->name.length + 1;
    char *result = allocate(size);
    snprintf(result, size, "%s%s%s%.*s", prefix, type, is_method ? "." : "",
             (int)function->name.length, function->name.start);
    return result;
}

// --- Erreurs à l'exécution ---

#define MAX_OTHER_ARGUMENTS 3

// Appelle une fonction de runtime.c qui peut signaler une erreur : ses trois premiers
// paramètres sont le fichier, la ligne et la colonne. others contient les suivants.
static LLVMValueRef call_with_position(Codegen *codegen, LLVMValueRef function, Token token,
                                       LLVMValueRef *others, unsigned count) {
    LLVMValueRef arguments[3 + MAX_OTHER_ARGUMENTS] = {
        codegen->file_name,
        int_constant(codegen, token.line),
        int_constant(codegen, token.column),
    };
    for (unsigned i = 0; i < count; i++) {
        arguments[3 + i] = others[i];
    }
    return call_function(codegen, function, arguments, 3 + count);
}

// Quitte la fonction. L'appelante fera de même, jusqu'au pcall.
static void return_after_failure(Codegen *codegen) {
    LLVMTypeRef result = LLVMGetReturnType(LLVMGlobalGetValueType(codegen->function));
    if (!codegen->has_pcall) {
        LLVMBuildUnreachable(codegen->builder); // L'erreur a déjà arrêté le programme.
    } else if (result == codegen->nothing_type) {
        LLVMBuildRetVoid(codegen->builder);
    } else {
        LLVMBuildRet(codegen->builder, LLVMConstNull(result)); // Personne ne le lira.
    }
}

// La plus récente variable qui possède un objet, à partir de variable. NULL s'il n'y en a
// plus dans la fonction.
static Variable *last_owner(Variable *variable) {
    while (variable != NULL && !variable->is_global &&
           (!is_counted(variable->type) || variable->is_lent)) {
        variable = variable->previous;
    }
    return variable == NULL || variable->is_global ? NULL : variable;
}

// Bloc où aller quand une erreur se produit alors que la fonction possède les objets de held
// et ceux de variables. Chaque bloc rend un seul objet, puis saute à celui qui rend les
// suivants : un bloc sert ainsi à toutes les erreurs qui passent par lui. Sans pcall, rien
// n'est à rendre.
static LLVMBasicBlockRef failure_block_of(Codegen *codegen, Held *held, Variable *variables) {
    Variable *variable = held == NULL ? last_owner(variables) : NULL;
    if (!codegen->has_pcall) {
        held = NULL;
        variable = NULL;
    }
    LLVMBasicBlockRef block = held != NULL       ? held->failure
                              : variable != NULL ? variable->failure
                                                 : codegen->failure;
    if (block != NULL) {
        return block;
    }

    LLVMBasicBlockRef current = current_block(codegen);
    block = new_block(codegen, "failure");
    continue_in(codegen, block);
    if (held != NULL) {
        held->failure = block;
        call_function(codegen, codegen->cold_release, &held->object, 1);
        LLVMBuildBr(codegen->builder, failure_block_of(codegen, held->previous, variables));
    } else if (variable != NULL) {
        variable->failure = block;
        LLVMValueRef object = LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                             variable->storage, "object");
        call_function(codegen, codegen->cold_release, &object, 1);
        LLVMBuildBr(codegen->builder, failure_block_of(codegen, NULL, variable->previous));
    } else {
        codegen->failure = block;
        return_after_failure(codegen);
    }
    continue_in(codegen, current);
    return block;
}

// Bloc où aller quand une erreur se produit ici.
static LLVMBasicBlockRef failure_block(Codegen *codegen) {
    return failure_block_of(codegen, codegen->held, codegen->variables);
}

// À appeler après toute fonction qui peut échouer : si c'est le cas, on revient à
// l'appelante. Sinon, la suite du code va dans un nouveau bloc. Sans aucun pcall dans le
// programme, une erreur l'arrête toujours : ces tests, qui ralentissent fib(40) de 18 %,
// sont alors inutiles.
static void leave_if_failed(Codegen *codegen) {
    if (!codegen->has_pcall) {
        return;
    }
    LLVMBasicBlockRef failure = failure_block(codegen);
    LLVMBasicBlockRef valid = new_block(codegen, "valid");
    LLVMTypeRef byte = LLVMInt8TypeInContext(codegen->context); // Un bool du C.
    LLVMValueRef has_failed =
        LLVMBuildLoad2(codegen->builder, byte, codegen->has_failed, "has_failed");
    LLVMValueRef is_valid = LLVMBuildIsNull(codegen->builder, has_failed, "is_valid");
    LLVMBuildCondBr(codegen->builder, is_valid, valid, failure);
    continue_in(codegen, valid);
}

// Si condition est vraie, signale une erreur avec error_function puis quitte la fonction.
// Sinon, la suite du code va dans un nouveau bloc. details contient les arguments
// d'error_function après la position.
static void fail_with_details_if(Codegen *codegen, LLVMValueRef condition,
                                 LLVMValueRef error_function, Token token,
                                 LLVMValueRef *details, unsigned count) {
    LLVMBasicBlockRef failure = failure_block(codegen);
    LLVMBasicBlockRef error = new_block(codegen, "error");
    LLVMBasicBlockRef valid = new_block(codegen, "valid");
    LLVMBuildCondBr(codegen->builder, condition, error, valid);

    continue_in(codegen, error);
    call_with_position(codegen, error_function, token, details, count);
    LLVMBuildBr(codegen->builder, failure);

    continue_in(codegen, valid);
}

static void fail_if(Codegen *codegen, LLVMValueRef condition, LLVMValueRef error_function,
                    Token token) {
    fail_with_details_if(codegen, condition, error_function, token, NULL, 0);
}

// --- Opérations ---

// Calcule avec une opération de LLVM qui renvoie deux valeurs : le résultat, et
// un bool vrai en cas de dépassement.
static LLVMValueRef checked_operation(Codegen *codegen, const char *intrinsic,
                                      LLVMValueRef left, LLVMValueRef right,
                                      Token token) {
    unsigned id = LLVMLookupIntrinsicID(intrinsic, strlen(intrinsic));
    LLVMValueRef function =
        LLVMGetIntrinsicDeclaration(codegen->module, id, &codegen->int_type, 1);
    LLVMValueRef both = call_function(codegen, function,
                                      (LLVMValueRef[]){left, right}, 2);
    LLVMValueRef result = LLVMBuildExtractValue(codegen->builder, both, 0, "result");
    LLVMValueRef overflow = LLVMBuildExtractValue(codegen->builder, both, 1, "overflow");

    fail_if(codegen, overflow, codegen->overflow_error, token);
    return result;
}

// Commun à // et % : diviser par zéro ferait planter le processeur.
static void fail_if_zero(Codegen *codegen, LLVMValueRef divisor, Token token) {
    LLVMValueRef by_zero = LLVMBuildICmp(codegen->builder, LLVMIntEQ, divisor,
                                         int_constant(codegen, 0), "by_zero");
    fail_if(codegen, by_zero, codegen->division_error, token);
}

// Le plus petit int // -1 ferait aussi planter le processeur : le résultat est
// trop grand d'une unité pour un int.
static void fail_if_quotient_too_large(Codegen *codegen, LLVMValueRef left,
                                       LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef is_minimum = LLVMBuildICmp(builder, LLVMIntEQ, left,
                                            int_constant(codegen, INT64_MIN), "is_minimum");
    LLVMValueRef by_minus_one = LLVMBuildICmp(builder, LLVMIntEQ, right,
                                              int_constant(codegen, -1), "by_minus_one");
    LLVMValueRef overflow = LLVMBuildAnd(builder, is_minimum, by_minus_one, "overflow");
    fail_if(codegen, overflow, codegen->overflow_error, token);
}

// Le processeur arrondit vers zéro, Azur vers le bas : -7 // 2 donne -4 et non
// -3. Il faut donc retirer 1 quand la division ne tombe pas juste et que le
// résultat est négatif.
static LLVMValueRef floor_division(Codegen *codegen, LLVMValueRef left,
                                   LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    fail_if_zero(codegen, right, token);
    fail_if_quotient_too_large(codegen, left, right, token);

    LLVMValueRef quotient = LLVMBuildSDiv(builder, left, right, "quotient");
    LLVMValueRef remainder = LLVMBuildSRem(builder, left, right, "remainder");
    LLVMValueRef inexact = LLVMBuildICmp(builder, LLVMIntNE, remainder, zero, "inexact");
    // Le ou exclusif de deux int est négatif si leurs signes diffèrent.
    LLVMValueRef signs = LLVMBuildXor(builder, left, right, "signs");
    LLVMValueRef negative = LLVMBuildICmp(builder, LLVMIntSLT, signs, zero, "negative");
    LLVMValueRef round_down = LLVMBuildAnd(builder, inexact, negative, "round_down");

    LLVMValueRef lower = LLVMBuildSub(builder, quotient, int_constant(codegen, 1), "lower");
    return LLVMBuildSelect(builder, round_down, lower, quotient, "floor");
}

// Reste de la division qui arrondit vers le bas. On a donc toujours
// a == (a // b) * b + a % b.
static LLVMValueRef floor_remainder(Codegen *codegen, LLVMValueRef left,
                                    LLVMValueRef right, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    fail_if_zero(codegen, right, token);

    // Le processeur calcule le quotient en même temps que le reste. Avec le plus
    // petit int et -1, ce quotient dépasse et le programme planterait, alors que
    // le reste vaut simplement 0. Diviser par 1 donne aussi un reste de 0, sans
    // ce risque : on remplace donc -1 par 1.
    LLVMValueRef by_minus_one = LLVMBuildICmp(builder, LLVMIntEQ, right,
                                              int_constant(codegen, -1), "by_minus_one");
    LLVMValueRef divisor = LLVMBuildSelect(builder, by_minus_one,
                                           int_constant(codegen, 1), right, "divisor");
    LLVMValueRef remainder = LLVMBuildSRem(builder, left, divisor, "remainder");

    // Le reste du processeur a le signe de la valeur divisée, celui d'Azur a le
    // signe du diviseur : -7 % 2 donne 1 et non -1. Si les signes diffèrent,
    // ajouter le diviseur corrige : -1 + 2 = 1. Un reste nul est déjà juste.
    LLVMValueRef inexact = LLVMBuildICmp(builder, LLVMIntNE, remainder, zero, "inexact");
    LLVMValueRef signs = LLVMBuildXor(builder, remainder, right, "signs");
    LLVMValueRef opposite = LLVMBuildICmp(builder, LLVMIntSLT, signs, zero, "opposite");
    LLVMValueRef must_correct = LLVMBuildAnd(builder, inexact, opposite, "must_correct");

    LLVMValueRef corrected = LLVMBuildAdd(builder, remainder, right, "corrected");
    return LLVMBuildSelect(builder, must_correct, corrected, remainder, "floor");
}

static LLVMValueRef int_to_float(Codegen *codegen, LLVMValueRef value) {
    return LLVMBuildSIToFP(codegen->builder, value, codegen->float_type, "float");
}

// Coupe vers zéro. Une valeur trop grande ou NaN est une erreur : le résultat
// du processeur serait n'importe quoi.
static LLVMValueRef float_to_int(Codegen *codegen, LLVMValueRef value, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    // -2^63 est le plus petit int. 2^63 est juste au-dessus du plus grand, qui n'a
    // pas d'écriture exacte en float.
    LLVMValueRef lowest = LLVMConstReal(codegen->float_type, -0x1p63);
    LLVMValueRef above = LLVMConstReal(codegen->float_type, 0x1p63);
    LLVMValueRef high_enough = LLVMBuildFCmp(builder, LLVMRealOGE, value, lowest, "high_enough");
    LLVMValueRef low_enough = LLVMBuildFCmp(builder, LLVMRealOLT, value, above, "low_enough");
    LLVMValueRef fits = LLVMBuildAnd(builder, high_enough, low_enough, "fits");
    fail_if(codegen, LLVMBuildNot(builder, fits, "too_large"),
            codegen->conversion_error, token);
    return LLVMBuildFPToSI(builder, value, codegen->int_type, "int");
}

static LLVMValueRef compare(Codegen *codegen, LLVMIntPredicate predicate,
                            LLVMValueRef left, LLVMValueRef right) {
    return LLVMBuildICmp(codegen->builder, predicate, left, right, "comparison");
}

// --- Expressions ---

static LLVMValueRef generate_expression(Codegen *codegen, const Expression *expression);
static LLVMValueRef generate_access(Codegen *codegen, const Expression *access, bool lend);

// Seul un appel exécute du code qui peut modifier un champ ou une case.
static bool contains_call(const Expression *expression) {
    if (expression == NULL) {
        return false;
    }
    for (const Expression *argument = expression->arguments; argument != NULL;
         argument = argument->next) {
        if (contains_call(argument) || contains_call(argument->entry_key)) {
            return true;
        }
    }
    return expression->kind == EXPRESSION_CALL ||
           expression->kind == EXPRESSION_METHOD_CALL ||
           contains_call(expression->left) || contains_call(expression->right);
}

// Vrai pour a, a.b, a.b[i].c... : tant qu'aucun code ne s'exécute, a garde ces objets en
// vie, il est donc inutile de les compter. Un champ weak, lui, ne garde rien en vie.
static bool is_path(const Expression *expression) {
    while ((expression->kind == EXPRESSION_FIELD && expression->left->converted == NULL &&
            !expression->field->is_weak) ||
           (expression->kind == EXPRESSION_INDEX && expression->left->converted == NULL &&
            !contains_call(expression->right))) {
        expression = expression->left;
    }
    return expression->kind == EXPRESSION_VARIABLE;
}

// Valeur utilisée puis oubliée, à rendre avec release_operand.
typedef struct {
    LLVMValueRef value;
    bool must_release;
} Operand;

// used_now : aucun autre code ne s'exécute entre cette lecture et la dernière
// utilisation de la valeur.
static Operand generate_operand(Codegen *codegen, const Expression *expression,
                                bool used_now) {
    if (used_now && expression->converted == NULL && !reads_variable(expression) &&
        is_path(expression)) {
        return (Operand){generate_access(codegen, expression, true), false};
    }
    bool is_owned = is_counted(ast_value_type(expression)) && !reads_variable(expression);
    LLVMValueRef value = generate_expression(codegen, expression);
    if (is_owned) {
        hold(codegen, value);
    }
    return (Operand){value, is_owned};
}

// Rien ne doit pouvoir échouer entre les release_operand d'une même opération.
static void release_operand(Codegen *codegen, Operand operand) {
    if (operand.must_release) {
        let_go(codegen);
        release(codegen, operand.value);
    }
}

// Comme generate_expression, mais l'appelant possède toujours le résultat.
static LLVMValueRef generate_owned(Codegen *codegen, const Expression *expression) {
    LLVMValueRef value = generate_expression(codegen, expression);
    if (is_counted(ast_value_type(expression)) && reads_variable(expression)) {
        retain(codegen, value);
    }
    return value;
}

// Un texte écrit dans le code est une constante du programme, de même forme que les
// objets de runtime.c (String). Son compteur négatif dit de ne jamais y toucher.
static LLVMValueRef string_constant(Codegen *codegen, const char *text, size_t length) {
    LLVMValueRef fields[] = {
        int_constant(codegen, -1),
        LLVMConstNull(codegen->object_type),
        int_constant(codegen, (int64_t)length),
        LLVMConstStringInContext2(codegen->context, text, length, false),
    };

    LLVMValueRef object = LLVMConstStructInContext(codegen->context, fields, 4, false);
    LLVMValueRef global = LLVMAddGlobal(codegen->module, LLVMTypeOf(object), ".text");
    LLVMSetInitializer(global, object);
    LLVMSetGlobalConstant(global, true);
    LLVMSetLinkage(global, LLVMPrivateLinkage);
    return global;
}

static LLVMValueRef generate_string(Codegen *codegen, Token token) {
    char *text = allocate(token.length);
    size_t length = decode_string(token, text);
    LLVMValueRef constant = string_constant(codegen, text, length);
    free(text);
    return constant;
}

// and et or : la partie droite a son propre bloc, sauté si la gauche suffit.
static LLVMValueRef generate_logic(Codegen *codegen, const Expression *binary) {
    bool is_and = binary->token.kind == TOKEN_AND;
    LLVMValueRef left = generate_expression(codegen, binary->left);
    LLVMBasicBlockRef left_end = current_block(codegen);
    LLVMBasicBlockRef right_block = new_block(codegen, "right");
    LLVMBasicBlockRef end = new_block(codegen, "end_logic");

    if (is_and) {
        LLVMBuildCondBr(codegen->builder, left, right_block, end);
    } else {
        LLVMBuildCondBr(codegen->builder, left, end, right_block);
    }

    continue_in(codegen, right_block);
    LLVMValueRef right = generate_expression(codegen, binary->right);
    // La partie droite a pu créer des blocs : on relit donc le bloc courant.
    LLVMBasicBlockRef right_end = current_block(codegen);
    LLVMBuildBr(codegen->builder, end);

    // phi choisit une valeur selon le bloc d'où l'on arrive. En venant de la
    // gauche, le résultat est connu : false pour and, true pour or.
    continue_in(codegen, end);
    LLVMValueRef result = LLVMBuildPhi(codegen->builder, codegen->bool_type, "logic");
    LLVMValueRef values[] = {LLVMConstInt(codegen->bool_type, !is_and, false), right};
    LLVMBasicBlockRef origins[] = {left_end, right_end};
    LLVMAddIncoming(result, values, origins, 2);
    return result;
}

static _Noreturn void stop_on_unknown_operator(Token token) {
    // Un opérateur accepté par le vérificateur mais oublié ici.
    diagnostic_report_tool(DIAG_INTERNAL, token_kind_name(token.kind));
    exit(EXIT_FAILURE);
}

static LLVMValueRef generate_float_operation(Codegen *codegen, Token token,
                                             LLVMValueRef left, LLVMValueRef right) {
    LLVMBuilderRef builder = codegen->builder;
    switch (token.kind) {
    case TOKEN_PLUS:
        return LLVMBuildFAdd(builder, left, right, "sum");
    case TOKEN_MINUS:
        return LLVMBuildFSub(builder, left, right, "difference");
    case TOKEN_STAR:
        return LLVMBuildFMul(builder, left, right, "product");
    case TOKEN_SLASH:
        return LLVMBuildFDiv(builder, left, right, "quotient");
    // Avec NaN, toutes ces comparaisons sont fausses (O : « ordered »), sauf ~=
    // qui est vraie (U : « unordered »).
    case TOKEN_EQUAL_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOEQ, left, right, "comparison");
    case TOKEN_NOT_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealUNE, left, right, "comparison");
    case TOKEN_LESS:
        return LLVMBuildFCmp(builder, LLVMRealOLT, left, right, "comparison");
    case TOKEN_LESS_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOLE, left, right, "comparison");
    case TOKEN_GREATER:
        return LLVMBuildFCmp(builder, LLVMRealOGT, left, right, "comparison");
    case TOKEN_GREATER_EQUAL:
        return LLVMBuildFCmp(builder, LLVMRealOGE, left, right, "comparison");
    default:
        stop_on_unknown_operator(token);
    }
}

// Place pour une valeur sur la pile. La réservation se fait au début de la fonction :
// dans une boucle, elle prendrait une nouvelle place à chaque tour.
static LLVMValueRef reserve_stack(Codegen *codegen, LLVMTypeRef type, const char *name) {
    LLVMBasicBlockRef current = current_block(codegen);
    LLVMBasicBlockRef entry = LLVMGetEntryBasicBlock(codegen->function);
    LLVMPositionBuilder(codegen->builder, entry, LLVMGetFirstInstruction(entry));
    LLVMValueRef slot = LLVMBuildAlloca(codegen->builder, type, name);
    continue_in(codegen, current);
    return slot;
}

static bool is_concatenation(const Expression *expression) {
    return expression->kind == EXPRESSION_BINARY && expression->token.kind == TOKEN_DOT_DOT;
}

// a .. b .. c se lit (a .. b) .. c. Coller tous les morceaux d'un coup évite de créer un
// texte pour rien à chaque étape.
static LLVMValueRef generate_concatenation(Codegen *codegen, const Expression *binary) {
    unsigned count = 2;
    for (const Expression *left = binary->left; is_concatenation(left); left = left->left) {
        count++;
    }
    // De droite à gauche, car c'est ainsi que l'arbre se parcourt.
    const Expression **parts = allocate(count * sizeof(Expression *));
    const Expression *rest = binary;
    for (unsigned i = count - 1; i > 0; i--) {
        parts[i] = rest->right;
        rest = rest->left;
    }
    parts[0] = rest;

    LLVMTypeRef type = LLVMArrayType2(codegen->object_type, count);
    LLVMValueRef list = reserve_stack(codegen, type, "parts");
    Operand *operands = allocate(count * sizeof(Operand));
    for (unsigned i = 0; i < count; i++) {
        bool used_now = true;
        for (unsigned j = i + 1; j < count; j++) {
            used_now = used_now && !contains_call(parts[j]);
        }
        operands[i] = generate_operand(codegen, parts[i], used_now);
    }
    for (unsigned i = 0; i < count; i++) {
        LLVMValueRef index = int_constant(codegen, i);
        LLVMBuildStore(codegen->builder, operands[i].value,
                       LLVMBuildGEP2(codegen->builder, codegen->object_type, list, &index, 1,
                                     "part"));
    }
    LLVMValueRef arguments[] = {list, int_constant(codegen, count)};
    LLVMValueRef result = call_function(codegen, codegen->concatenate, arguments, 2);
    for (unsigned i = 0; i < count; i++) {
        release_operand(codegen, operands[i]);
    }
    free(operands);
    free(parts);
    return result;
}

// Pour == et ~= entre objets.
static LLVMValueRef generate_object_comparison(Codegen *codegen,
                                               const Expression *binary) {
    Operand left = generate_operand(codegen, binary->left, !contains_call(binary->right));
    Operand right = generate_operand(codegen, binary->right, true);
    LLVMValueRef arguments[] = {left.value, right.value};
    LLVMValueRef result;
    const Type *type = ast_value_type(binary->left);
    if (type->kind == TYPE_STRING) {
        result = call_function(codegen, codegen->string_equal, arguments, 2);
    } else if (type->kind == TYPE_ANY) {
        result = call_function(codegen, codegen->any_equal, arguments, 2);
    } else {
        // Comme en Lua : deux tables sont égales si c'est la même.
        result = compare(codegen, LLVMIntEQ, left.value, right.value);
    }
    if (binary->token.kind == TOKEN_NOT_EQUAL) {
        result = LLVMBuildNot(codegen->builder, result, "different");
    }
    release_operand(codegen, left);
    release_operand(codegen, right);
    return result;
}

// Pour des int et des bool.
static LLVMValueRef generate_int_operation(Codegen *codegen, Token token,
                                           LLVMValueRef left, LLVMValueRef right) {
    switch (token.kind) {
    case TOKEN_PLUS:
        return checked_operation(codegen, "llvm.sadd.with.overflow", left, right, token);
    case TOKEN_MINUS:
        return checked_operation(codegen, "llvm.ssub.with.overflow", left, right, token);
    case TOKEN_STAR:
        return checked_operation(codegen, "llvm.smul.with.overflow", left, right, token);
    case TOKEN_SLASH:
        return LLVMBuildFDiv(codegen->builder, int_to_float(codegen, left),
                             int_to_float(codegen, right), "quotient");
    case TOKEN_SLASH_SLASH:
        return floor_division(codegen, left, right, token);
    case TOKEN_PERCENT:
        return floor_remainder(codegen, left, right, token);
    case TOKEN_EQUAL_EQUAL:
        return compare(codegen, LLVMIntEQ, left, right);
    case TOKEN_NOT_EQUAL:
        return compare(codegen, LLVMIntNE, left, right);
    case TOKEN_LESS:
        return compare(codegen, LLVMIntSLT, left, right);
    case TOKEN_LESS_EQUAL:
        return compare(codegen, LLVMIntSLE, left, right);
    case TOKEN_GREATER:
        return compare(codegen, LLVMIntSGT, left, right);
    case TOKEN_GREATER_EQUAL:
        return compare(codegen, LLVMIntSGE, left, right);
    default:
        stop_on_unknown_operator(token);
    }
}

static LLVMValueRef generate_nil_comparison(Codegen *codegen, const Expression *binary) {
    const Expression *compared =
        binary->left->kind == EXPRESSION_NIL ? binary->right : binary->left;
    Operand operand = generate_operand(codegen, compared, true);
    LLVMValueRef is_nil;
    if (is_counted(compared->type)) {
        is_nil = LLVMBuildIsNull(codegen->builder, operand.value, "is_nil");
    } else {
        LLVMValueRef exists =
            LLVMBuildExtractValue(codegen->builder, operand.value, 0, "exists");
        is_nil = LLVMBuildNot(codegen->builder, exists, "is_nil");
    }
    release_operand(codegen, operand);
    return binary->token.kind == TOKEN_EQUAL_EQUAL
               ? is_nil
               : LLVMBuildNot(codegen->builder, is_nil, "exists");
}

static LLVMValueRef generate_binary(Codegen *codegen, const Expression *binary) {
    Token token = binary->token;
    if (token.kind == TOKEN_AND || token.kind == TOKEN_OR) {
        return generate_logic(codegen, binary);
    }
    if (binary->left->kind == EXPRESSION_NIL || binary->right->kind == EXPRESSION_NIL) {
        return generate_nil_comparison(codegen, binary);
    }
    if (token.kind == TOKEN_DOT_DOT) {
        return generate_concatenation(codegen, binary);
    }
    if (is_counted(ast_value_type(binary->left))) {
        return generate_object_comparison(codegen, binary);
    }

    LLVMValueRef left = generate_expression(codegen, binary->left);
    LLVMValueRef right = generate_expression(codegen, binary->right);
    if (ast_value_type(binary->left)->kind == TYPE_FLOAT) {
        return generate_float_operation(codegen, token, left, right);
    }
    return generate_int_operation(codegen, token, left, right);
}

// --- Tableaux ---

// Rang des champs dans Array (runtime.c), après l'en-tête.
enum { ARRAY_LENGTH = HEADER_FIELDS, ARRAY_CAPACITY, ARRAY_DATA, ARRAY_FIELDS };

static LLVMValueRef load_array_field(const Codegen *codegen, LLVMValueRef array,
                                     unsigned field) {
    LLVMValueRef address = LLVMBuildStructGEP2(codegen->builder, codegen->array_layout,
                                               array, field, "array_field");
    LLVMTypeRef type = LLVMStructGetTypeAtIndex(codegen->array_layout, field);
    return LLVMBuildLoad2(codegen->builder, type, address, "array_field");
}

// Adresse de la case index, qui doit exister. La première porte le numéro 1.
static LLVMValueRef element_address(const Codegen *codegen, const Type *array_type,
                                    LLVMValueRef array, LLVMValueRef index) {
    LLVMValueRef data = load_array_field(codegen, array, ARRAY_DATA);
    LLVMValueRef offset =
        LLVMBuildSub(codegen->builder, index, int_constant(codegen, 1), "offset");
    return LLVMBuildGEP2(codegen->builder, llvm_type(codegen, array_type->element), data,
                         &offset, 1, "element");
}

// Vrai si index n'est pas entre 1 et la longueur. Sans signe, un seul test suffit :
// 0 - 1 et les nombres négatifs deviennent immenses.
static LLVMValueRef is_outside(const Codegen *codegen, LLVMValueRef array,
                               LLVMValueRef index) {
    LLVMValueRef length = load_array_field(codegen, array, ARRAY_LENGTH);
    LLVMValueRef offset =
        LLVMBuildSub(codegen->builder, index, int_constant(codegen, 1), "offset");
    return LLVMBuildICmp(codegen->builder, LLVMIntUGE, offset, length, "outside");
}

static LLVMValueRef generate_index(Codegen *codegen, const Expression *access, bool lend) {
    const Type *array_type = access->left->type;
    Operand array =
        generate_operand(codegen, access->left, !contains_call(access->right));
    LLVMValueRef index = generate_expression(codegen, access->right);

    LLVMValueRef outside = is_outside(codegen, array.value, index);
    LLVMValueRef details[] = {index, load_array_field(codegen, array.value, ARRAY_LENGTH)};
    fail_with_details_if(codegen, outside, codegen->outside_error, access->token, details, 2);

    LLVMValueRef value = LLVMBuildLoad2(
        codegen->builder, llvm_type(codegen, access->type),
        element_address(codegen, array_type, array.value, index), "value");
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    release_operand(codegen, array);
    return value;
}

static LLVMValueRef element_size(const Codegen *codegen, const Type *array_type) {
    return LLVMSizeOf(llvm_type(codegen, array_type->element));
}

static unsigned count_expressions(const Expression *expression) {
    unsigned count = 0;
    for (; expression != NULL; expression = expression->next) {
        count++;
    }
    return count;
}

// Calcule toutes les valeurs d'une table avant de la créer : si l'une échoue, il n'y a
// ainsi jamais de table à moitié remplie à rendre. L'appelant possède ces valeurs, et doit
// libérer la liste.
static LLVMValueRef *generate_entries(Codegen *codegen, const Expression *table) {
    unsigned count = count_expressions(table->arguments);
    LLVMValueRef *values = allocate(count * sizeof(LLVMValueRef));
    unsigned index = 0;
    unsigned held = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        values[index] = generate_owned(codegen, entry);
        if (is_counted(ast_value_type(entry))) {
            hold(codegen, values[index]);
            held++;
        }
        index++;
    }
    for (; held > 0; held--) {
        let_go(codegen); // Rien ne peut plus échouer avant leur rangement.
    }
    return values;
}

static LLVMValueRef generate_array(Codegen *codegen, const Expression *table) {
    LLVMValueRef *values = generate_entries(codegen, table);
    unsigned length = count_expressions(table->arguments);
    LLVMValueRef arguments[] = {
        int_constant(codegen, length),
        element_size(codegen, table->type),
        LLVMConstInt(codegen->bool_type, is_counted(table->type->element), false),
    };
    LLVMValueRef array = call_function(codegen, codegen->new_array, arguments, 3);

    for (unsigned i = 0; i < length; i++) {
        LLVMBuildStore(codegen->builder, values[i],
                       element_address(codegen, table->type, array,
                                       int_constant(codegen, i + 1)));
    }
    free(values);
    return array;
}

// --- Dictionnaires ---

// Rang des champs lus dans Dictionary (runtime.c), après l'en-tête.
enum { DICTIONARY_LENGTH = HEADER_FIELDS, DICTIONARY_ADDITIONS, DICTIONARY_FIELDS };

static LLVMValueRef load_dictionary_field(const Codegen *codegen, LLVMValueRef dictionary,
                                          unsigned field) {
    LLVMValueRef address = LLVMBuildStructGEP2(codegen->builder, codegen->dictionary_layout,
                                               dictionary, field, "dictionary_field");
    return LLVMBuildLoad2(codegen->builder, codegen->int_type, address, "dictionary_field");
}

// Clé d'un dictionnaire, comme runtime.c la reçoit. bits est l'int, ou l'adresse du texte.
typedef struct {
    LLVMValueRef bits;
    LLVMValueRef is_string;
    Operand operand; // À rendre après usage.
} Key;

static Key text_key(Codegen *codegen, Token name) {
    LLVMValueRef text = string_constant(codegen, name.start, name.length);
    return (Key){LLVMBuildPtrToInt(codegen->builder, text, codegen->int_type, "key"),
                 LLVMConstInt(codegen->bool_type, true, false), {text, false}};
}

static Key int_key(Codegen *codegen, LLVMValueRef value) {
    return (Key){value, LLVMConstInt(codegen->bool_type, false, false), {value, false}};
}

// Clé calculée par l'auteur, entre crochets.
static Key generate_key(Codegen *codegen, const Expression *expression, bool used_now) {
    Operand operand = generate_operand(codegen, expression, used_now);
    Key key = int_key(codegen, operand.value);
    TypeKind kind = ast_value_type(expression)->kind;
    if (kind == TYPE_STRING) {
        key.bits = LLVMBuildPtrToInt(codegen->builder, operand.value, codegen->int_type, "key");
        key.is_string = LLVMConstInt(codegen->bool_type, true, false);
    } else if (kind == TYPE_ANY) {
        call_with_position(codegen, codegen->any_check_key, expression->token,
                           &operand.value, 1);
        leave_if_failed(codegen);
        key.bits = call_function(codegen, codegen->any_key, &operand.value, 1);
        key.is_string = call_function(codegen, codegen->any_is_string, &operand.value, 1);
    }
    key.operand = operand;
    return key;
}

// Clé de d[clé] ou de x.nom.
static Key generate_access_key(Codegen *codegen, const Expression *access, bool used_now) {
    return access->kind == EXPRESSION_FIELD
               ? text_key(codegen, access->token)
               : generate_key(codegen, access->right, used_now);
}

// empty est le nil du type voulu, qui n'est pas compté.
static LLVMValueRef make_optional(const Codegen *codegen, LLVMValueRef empty,
                                  LLVMValueRef value) {
    LLVMValueRef exists = LLVMConstInt(codegen->bool_type, true, false);
    LLVMValueRef optional =
        LLVMBuildInsertValue(codegen->builder, empty, exists, 0, "optional");
    return LLVMBuildInsertValue(codegen->builder, optional, value, 1, "optional");
}

// Continue dans end, où l'on arrive par deux blocs. Donne first si c'est par first_origin,
// second si c'est par second_origin.
static LLVMValueRef choose(Codegen *codegen, LLVMBasicBlockRef end, LLVMValueRef first,
                           LLVMBasicBlockRef first_origin, LLVMValueRef second,
                           LLVMBasicBlockRef second_origin) {
    continue_in(codegen, end);
    LLVMValueRef result = LLVMBuildPhi(codegen->builder, LLVMTypeOf(first), "chosen");
    LLVMAddIncoming(result, (LLVMValueRef[]){first, second},
                    (LLVMBasicBlockRef[]){first_origin, second_origin}, 2);
    return result;
}

// Lit la valeur de type element rangée à address, ou donne nil si address est nulle.
// optional est le type du résultat : element suivi de ?, ou any.
static LLVMValueRef load_optional(Codegen *codegen, const Type *optional,
                                  const Type *element, LLVMValueRef address, bool lend) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, optional));
    LLVMBasicBlockRef start = current_block(codegen);
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef end = new_block(codegen, "end_find");
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, address, "is_absent"), end, found);

    continue_in(codegen, found);
    LLVMValueRef value =
        LLVMBuildLoad2(builder, llvm_type(codegen, element), address, "value");
    if (!is_counted(optional)) {
        value = make_optional(codegen, empty, value);
    } else if (!lend) {
        retain(codegen, value);
    }
    LLVMBuildBr(builder, end);
    return choose(codegen, end, empty, start, value, found);
}

// d[clé], ou x.nom si x est un any : la valeur, ou nil.
static LLVMValueRef generate_lookup(Codegen *codegen, const Expression *access, bool lend) {
    const Type *type = ast_value_type(access->left);
    Operand dictionary =
        generate_operand(codegen, access->left, !contains_call(access->right));
    Key key = generate_access_key(codegen, access, true);
    LLVMValueRef arguments[] = {dictionary.value, key.bits, key.is_string};
    LLVMValueRef address = call_function(codegen, codegen->dictionary_find, arguments, 3);
    LLVMValueRef value = load_optional(codegen, access->type, type->element, address, lend);
    release_operand(codegen, key.operand);
    release_operand(codegen, dictionary);
    return value;
}

// Range value, que l'on possède. key reste à l'appelant.
static void set_entry(Codegen *codegen, const Type *type, LLVMValueRef dictionary, Key key,
                      LLVMValueRef value) {
    LLVMValueRef arguments[] = {dictionary, key.bits, key.is_string, value};
    if (type->element->kind == TYPE_ANY) {
        call_function(codegen, codegen->set_any, arguments, 4); // value peut valoir nil.
        return;
    }
    LLVMValueRef address = call_function(codegen, codegen->dictionary_add, arguments, 3);
    replace_value(codegen, type->element, address, value);
}

// position compte les valeurs sans clé, que seule une table any accepte.
static Key generate_entry_key(Codegen *codegen, const Expression *entry, int64_t *position) {
    if (entry->entry_key != NULL) {
        return generate_key(codegen, entry->entry_key, false);
    }
    if (entry->entry_name.length > 0) {
        return text_key(codegen, entry->entry_name);
    }
    (*position)++;
    return int_key(codegen, int_constant(codegen, *position));
}

// Même principe que generate_entries : tout est calculé avant de créer le dictionnaire.
static LLVMValueRef generate_dictionary(Codegen *codegen, const Expression *table) {
    const Type *type = table->type;
    bool has_objects = is_counted(type->element);
    unsigned length = count_expressions(table->arguments);
    Key *keys = allocate(length * sizeof(Key));
    LLVMValueRef *values = allocate(length * sizeof(LLVMValueRef));
    unsigned index = 0;
    int64_t position = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        keys[index] = generate_entry_key(codegen, entry, &position);
        values[index] = generate_owned(codegen, entry);
        if (has_objects) {
            hold(codegen, values[index]);
        }
        index++;
    }
    // Rien ne peut plus échouer. Les clés sont mêlées aux valeurs, mais release_operand
    // en retire autant plus bas : seul le nombre total compte.
    for (unsigned i = 0; has_objects && i < length; i++) {
        let_go(codegen);
    }

    LLVMValueRef argument = LLVMConstInt(codegen->bool_type, has_objects, false);
    LLVMValueRef dictionary = call_function(codegen, codegen->new_dictionary, &argument, 1);
    for (unsigned i = 0; i < length; i++) {
        set_entry(codegen, type, dictionary, keys[i], values[i]);
        release_operand(codegen, keys[i].operand);
    }
    free(keys);
    free(values);
    return dictionary;
}

// --- Longueur, opérateurs unaires et appels ---

static LLVMValueRef generate_length(Codegen *codegen, const Expression *measured) {
    Operand operand = generate_operand(codegen, measured, true);
    LLVMValueRef length;
    if (measured->type->kind == TYPE_ARRAY) {
        length = load_array_field(codegen, operand.value, ARRAY_LENGTH);
    } else if (measured->type->kind == TYPE_ANY) {
        length = call_with_position(codegen, codegen->any_length, measured->token,
                                    &operand.value, 1);
        leave_if_failed(codegen);
    } else if (measured->type->kind == TYPE_DICTIONARY) {
        length = load_dictionary_field(codegen, operand.value, DICTIONARY_LENGTH);
    } else {
        length = call_function(codegen, codegen->string_length, &operand.value, 1);
    }
    release_operand(codegen, operand);
    return length;
}

static LLVMValueRef generate_unary(Codegen *codegen, const Expression *unary) {
    if (unary->token.kind == TOKEN_HASH) {
        return generate_length(codegen, unary->right);
    }
    LLVMValueRef value = generate_expression(codegen, unary->right);

    if (unary->token.kind == TOKEN_NOT) {
        return LLVMBuildNot(codegen->builder, value, "not");
    }
    if (unary->type->kind == TYPE_FLOAT) {
        return LLVMBuildFNeg(codegen->builder, value, "opposite");
    }
    // -x est 0 - x, ce qui détecte aussi le dépassement du plus petit int.
    return checked_operation(codegen, "llvm.ssub.with.overflow",
                             int_constant(codegen, 0), value, unary->token);
}

static LLVMValueRef generate_print(Codegen *codegen, const Expression *argument) {
    Operand operand = generate_operand(codegen, argument, true);
    LLVMValueRef function = argument->type->kind == TYPE_FLOAT    ? codegen->print_float
                            : argument->type->kind == TYPE_BOOL   ? codegen->print_bool
                            : argument->type->kind == TYPE_STRING ? codegen->print_string
                            : argument->type->kind == TYPE_ANY    ? codegen->print_any
                                                            : codegen->print_int;
    LLVMValueRef result = call_function(codegen, function, &operand.value, 1);
    release_operand(codegen, operand);
    return result;
}

// error(message). Ce qui suit dans le même bloc n'est jamais exécuté.
static void generate_error(Codegen *codegen, const Expression *call) {
    Operand message = generate_operand(codegen, call->arguments, true);
    call_with_position(codegen, codegen->user_error, call->token, &message.value, 1);
    LLVMBuildBr(codegen->builder, failure_block(codegen));

    continue_in(codegen, new_block(codegen, "after_error"));
    release_operand(codegen, message);
}

static LLVMValueRef generate_string_conversion(Codegen *codegen, const Type *type,
                                               LLVMValueRef value) {
    LLVMValueRef function = type->kind == TYPE_FLOAT  ? codegen->string_from_float
                            : type->kind == TYPE_BOOL ? codegen->string_from_bool
                                                : codegen->string_from_int;
    return call_function(codegen, function, &value, 1);
}

// Donne un any à une fonction de runtime.c.
static LLVMValueRef generate_any_use(Codegen *codegen, LLVMValueRef function,
                                     const Expression *any) {
    Operand operand = generate_operand(codegen, any, true);
    LLVMValueRef result = call_function(codegen, function, &operand.value, 1);
    release_operand(codegen, operand);
    return result;
}

static LLVMValueRef generate_builtin_call(Codegen *codegen, const Expression *call) {
    const Expression *argument = call->arguments;
    if (call->builtin == BUILTIN_TYPE) {
        return generate_any_use(codegen, codegen->any_type, argument);
    }
    if (call->builtin == BUILTIN_STRING && argument->type->kind == TYPE_ANY) {
        return generate_any_use(codegen, codegen->string_from_any, argument);
    }
    if (call->builtin == BUILTIN_PRINT) {
        return generate_print(codegen, argument);
    }
    if (call->builtin == BUILTIN_ERROR) {
        generate_error(codegen, call);
        return NULL;
    }
    LLVMValueRef value = generate_expression(codegen, argument);
    switch (call->builtin) {
    case BUILTIN_INT:
        return float_to_int(codegen, value, call->token);
    case BUILTIN_FLOAT:
        return int_to_float(codegen, value);
    case BUILTIN_STRING:
        return generate_string_conversion(codegen, argument->type, value);
    case BUILTIN_PRINT:
    case BUILTIN_ERROR:
    case BUILTIN_TYPE:
    case BUILTIN_NONE:
        break;
    }
    return NULL;
}

// --- Fonctions extern ---

// Adresse des octets d'un string. Ils finissent par un '\0', comme le C l'attend.
static LLVMValueRef string_bytes(const Codegen *codegen, LLVMValueRef string) {
    // Même forme que String dans runtime.c : l'en-tête, la longueur, puis les octets.
    LLVMTypeRef fields[] = {codegen->int_type, codegen->object_type, codegen->int_type};
    LLVMTypeRef layout = LLVMStructTypeInContext(codegen->context, fields, 3, false);
    LLVMValueRef after = int_constant(codegen, 1);
    return LLVMBuildGEP2(codegen->builder, layout, string, &after, 1, "bytes");
}

static LLVMValueRef int_to_c_int(Codegen *codegen, LLVMValueRef value, Token token) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef result = LLVMBuildTrunc(builder, value, codegen->c_int_type, "c_int");
    // Si des bits ont été perdus, revenir à 64 bits donne un autre nombre.
    LLVMValueRef back = LLVMBuildSExt(builder, result, codegen->int_type, "back");
    fail_if(codegen, compare(codegen, LLVMIntNE, back, value), codegen->c_int_error, token);
    return result;
}

// Les autres types ont la même forme en C et en Azur.
static LLVMValueRef convert_to_c(Codegen *codegen, const Type *type, LLVMValueRef value,
                                 Token token) {
    switch (type->kind) {
    case TYPE_C_INT:
        return int_to_c_int(codegen, value, token);
    case TYPE_C_STRING:
        return string_bytes(codegen, value);
    default:
        return value;
    }
}

static LLVMValueRef convert_from_c(Codegen *codegen, const Type *type, LLVMValueRef value) {
    if (type != NULL && type->kind == TYPE_C_INT) {
        return LLVMBuildSExt(codegen->builder, value, codegen->int_type, "int");
    }
    if (type != NULL && type->kind == TYPE_C_STRING) {
        return call_function(codegen, codegen->string_from_c, &value, 1);
    }
    return value;
}

// --- Appels ---

// values contient les arguments, dans l'ordre.
static LLVMValueRef call_extern(Codegen *codegen, const Expression *call,
                                LLVMValueRef *values, unsigned count) {
    const Expression *argument = call->arguments;
    const Parameter *parameter = call->function->parameters;
    for (unsigned i = 0; i < count; i++) {
        values[i] = convert_to_c(codegen, parameter->type, values[i], argument->token);
        argument = argument->next;
        parameter = parameter->next;
    }
    LLVMValueRef result = call_function(codegen, call->function->code, values, count);
    return convert_from_c(codegen, call->function->return_type, result);
}

// Arguments d'un appel, à rendre avec release_arguments.
typedef struct {
    Operand *operands;
    LLVMValueRef *values;
    unsigned count;
} Arguments;

static Arguments generate_arguments(Codegen *codegen, const Expression *call) {
    unsigned count = count_expressions(call->arguments);
    Arguments arguments = {allocate(count * sizeof(Operand)),
                           allocate(count * sizeof(LLVMValueRef)), count};
    unsigned index = 0;
    for (const Expression *argument = call->arguments; argument != NULL;
         argument = argument->next) {
        // La fonction appelée peut modifier un champ : on ne le prête donc pas.
        arguments.operands[index] = generate_operand(codegen, argument, false);
        arguments.values[index] = arguments.operands[index].value;
        index++;
    }
    return arguments;
}

static void release_arguments(Codegen *codegen, Arguments arguments) {
    for (unsigned i = 0; i < arguments.count; i++) {
        release_operand(codegen, arguments.operands[i]);
    }
    free(arguments.values);
    free(arguments.operands);
}

static LLVMValueRef generate_call(Codegen *codegen, const Expression *call) {
    if (call->builtin != BUILTIN_NONE) {
        return generate_builtin_call(codegen, call);
    }
    Arguments arguments = generate_arguments(codegen, call);
    LLVMValueRef result;
    if (ast_is_extern(call->function)) {
        result = call_extern(codegen, call, arguments.values, arguments.count);
    } else {
        result = call_function(codegen, call->function->code, arguments.values,
                               arguments.count);
        leave_if_failed(codegen);
    }
    release_arguments(codegen, arguments);
    return result;
}

// Si lend est vrai, le champ est prêté : access doit être un chemin (is_path).
static LLVMValueRef generate_field(Codegen *codegen, const Expression *access,
                                   bool lend) {
    Operand owner = generate_operand(codegen, access->left, true);
    LLVMValueRef address =
        field_address(codegen, access->left->type->structure, owner.value, access->field);
    LLVMValueRef value = LLVMBuildLoad2(codegen->builder, llvm_type(codegen, access->type),
                                        address, "value");
    if (access->field->is_weak) {
        value = call_function(codegen, codegen->weak_target, &value, 1);
    }
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    release_operand(codegen, owner);
    return value;
}

static LLVMValueRef generate_variable(Codegen *codegen, const Expression *expression) {
    const Variable *variable = expression->variable;
    LLVMValueRef value = LLVMBuildLoad2(codegen->builder, llvm_type(codegen, variable->type),
                                        variable->storage, "value");
    // Un T? déjà testé s'utilise comme un T.
    bool is_tested = variable->type->kind == TYPE_OPTIONAL &&
                     expression->type->kind != TYPE_OPTIONAL;
    if (is_tested && !is_counted(variable->type)) {
        return LLVMBuildExtractValue(codegen->builder, value, 1, "value");
    }
    return value;
}

// Champ, case ou local de fichier.
static LLVMValueRef generate_access(Codegen *codegen, const Expression *access, bool lend) {
    if (access->kind != EXPRESSION_VARIABLE &&
        ast_value_type(access->left)->kind == TYPE_DICTIONARY) {
        return generate_lookup(codegen, access, lend);
    }
    if (access->kind == EXPRESSION_INDEX) {
        return generate_index(codegen, access, lend);
    }
    if (access->kind == EXPRESSION_FIELD) {
        return generate_field(codegen, access, lend);
    }
    LLVMValueRef value = generate_variable(codegen, access);
    if (is_counted(access->type) && !lend) {
        retain(codegen, value);
    }
    return value;
}

// Les champs absents de la table valent nil : le vérificateur garantit que ce sont
// des T?.
static void set_missing_fields(Codegen *codegen, const Expression *table,
                               LLVMValueRef object) {
    const Structure *structure = table->type->structure;
    for (const Field *field = structure->fields; field != NULL;
         field = field->next) {
        const Expression *entry = table->arguments;
        while (entry != NULL && entry->entry_field != field) {
            entry = entry->next;
        }
        if (entry == NULL) {
            LLVMBuildStore(codegen->builder,
                           LLVMConstNull(llvm_type(codegen, field->type)),
                           field_address(codegen, structure, object, field));
        }
    }
}

// Ce qu'il faut ranger dans field pour lui donner value. Possède value, et donne un objet
// possédé.
static LLVMValueRef field_content(Codegen *codegen, const Field *field, LLVMValueRef value) {
    if (!field->is_weak) {
        return value;
    }
    LLVMValueRef weak = call_function(codegen, codegen->weak_from, &value, 1);
    release(codegen, value);
    return weak;
}

static LLVMValueRef generate_struct(Codegen *codegen, const Expression *table) {
    LLVMValueRef *values = generate_entries(codegen, table);
    const Structure *structure = table->type->structure;
    LLVMValueRef destroy = structure->destroy != NULL
                               ? structure->destroy
                               : LLVMConstNull(codegen->object_type);
    LLVMValueRef arguments[] = {LLVMSizeOf(structure->layout), destroy};
    LLVMValueRef object = call_function(codegen, codegen->new_object, arguments, 2);

    unsigned index = 0;
    for (const Expression *entry = table->arguments; entry != NULL; entry = entry->next) {
        const Field *field = entry->entry_field;
        LLVMBuildStore(codegen->builder, field_content(codegen, field, values[index]),
                       field_address(codegen, structure, object, field));
        index++;
    }
    if (structure->has_weak_users) {
        LLVMBuildStore(codegen->builder, LLVMConstNull(codegen->object_type),
                       LLVMBuildStructGEP2(codegen->builder, structure->layout, object,
                                           WEAK_FIELD, "weak"));
    }
    free(values);
    set_missing_fields(codegen, table, object);
    return object;
}

// Transforme un T ou nil en T?.
static LLVMValueRef convert_to_optional(Codegen *codegen, const Expression *expression,
                                        LLVMValueRef value) {
    if (is_counted(expression->converted)) {
        return value; // Déjà une adresse, nulle pour nil.
    }
    LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, expression->converted));
    return expression->kind == EXPRESSION_NIL ? empty
                                              : make_optional(codegen, empty, value);
}

// --- any ---

// value est possédée, et n'est pas un T?.
static LLVMValueRef put_in_any(Codegen *codegen, const Type *type, LLVMValueRef value) {
    LLVMValueRef function = type->kind == TYPE_INT      ? codegen->any_from_int
                            : type->kind == TYPE_FLOAT  ? codegen->any_from_float
                            : type->kind == TYPE_BOOL   ? codegen->any_from_bool
                            : type->kind == TYPE_STRING ? codegen->any_from_string
                                                        : codegen->any_from_table;
    return call_function(codegen, function, &value, 1);
}

// any est prêté. Le résultat est possédé.
static LLVMValueRef take_from_any(Codegen *codegen, const Type *type, LLVMValueRef any,
                                  Token token) {
    LLVMValueRef function = type->kind == TYPE_INT      ? codegen->any_to_int
                            : type->kind == TYPE_FLOAT  ? codegen->any_to_float
                            : type->kind == TYPE_BOOL   ? codegen->any_to_bool
                            : type->kind == TYPE_STRING ? codegen->any_to_string
                                                        : codegen->any_to_table;
    LLVMValueRef value = call_with_position(codegen, function, token, &any, 1);
    leave_if_failed(codegen);
    return value;
}

// value est possédée. Un string? vaut nil quand son adresse est nulle, comme un any.
static LLVMValueRef convert_to_any(Codegen *codegen, const Expression *expression,
                                   LLVMValueRef value) {
    const Type *type = expression->type;
    if (type->kind == TYPE_NIL) {
        return value;
    }
    if (type->kind != TYPE_OPTIONAL) {
        return put_in_any(codegen, type, value);
    }
    if (is_counted(type)) {
        return put_in_any(codegen, type->element, value);
    }

    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef exists = LLVMBuildExtractValue(builder, value, 0, "exists");
    LLVMValueRef content = LLVMBuildExtractValue(builder, value, 1, "content");
    LLVMBasicBlockRef start = current_block(codegen);
    LLVMBasicBlockRef found = new_block(codegen, "found");
    LLVMBasicBlockRef end = new_block(codegen, "end_any");
    LLVMBuildCondBr(builder, exists, found, end);

    continue_in(codegen, found);
    LLVMValueRef any = put_in_any(codegen, type->element, content);
    LLVMBuildBr(builder, end);
    return choose(codegen, end, LLVMConstNull(codegen->object_type), start, any, found);
}

// Vérifie à l'exécution que any, que l'on possède, contient le type voulu.
static LLVMValueRef convert_from_any(Codegen *codegen, const Expression *expression,
                                     LLVMValueRef any) {
    const Type *type = expression->converted;
    LLVMValueRef value;
    hold(codegen, any); // Une erreur doit le rendre.
    if (type->kind != TYPE_OPTIONAL) {
        value = take_from_any(codegen, type, any, expression->token);
    } else {
        LLVMValueRef empty = LLVMConstNull(llvm_type(codegen, type));
        LLVMBasicBlockRef start = current_block(codegen);
        LLVMBasicBlockRef found = new_block(codegen, "found");
        LLVMBasicBlockRef end = new_block(codegen, "end_any");
        LLVMValueRef is_nil = LLVMBuildIsNull(codegen->builder, any, "is_nil");
        LLVMBuildCondBr(codegen->builder, is_nil, end, found);

        continue_in(codegen, found);
        value = take_from_any(codegen, type->element, any, expression->token);
        if (!is_counted(type)) {
            value = make_optional(codegen, empty, value);
        }
        LLVMBasicBlockRef found_end = current_block(codegen);
        LLVMBuildBr(codegen->builder, end);
        value = choose(codegen, end, empty, start, value, found_end);
    }
    let_go(codegen);
    release(codegen, any);
    return value;
}

static LLVMValueRef generate_table(Codegen *codegen, const Expression *table) {
    switch (table->type->kind) {
    case TYPE_ARRAY:
        return generate_array(codegen, table);
    case TYPE_DICTIONARY:
        return generate_dictionary(codegen, table);
    default:
        return generate_struct(codegen, table);
    }
}

static LLVMValueRef generate_unconverted(Codegen *codegen, const Expression *expression) {
    switch (expression->kind) {
    case EXPRESSION_INTEGER:
        return int_constant(codegen, expression->token.int_value);
    case EXPRESSION_FLOAT:
        return LLVMConstReal(codegen->float_type, expression->token.float_value);
    case EXPRESSION_STRING:
        return generate_string(codegen, expression->token);
    case EXPRESSION_BOOLEAN:
        return LLVMConstInt(codegen->bool_type,
                            expression->token.kind == TOKEN_TRUE, false);
    case EXPRESSION_VARIABLE:
        return reads_variable(expression) ? generate_variable(codegen, expression)
                                          : generate_access(codegen, expression, false);
    case EXPRESSION_NIL:
        return LLVMConstNull(codegen->object_type);
    case EXPRESSION_UNARY:
        return generate_unary(codegen, expression);
    case EXPRESSION_BINARY:
        return generate_binary(codegen, expression);
    case EXPRESSION_CALL:
    case EXPRESSION_METHOD_CALL:
        return generate_call(codegen, expression);
    case EXPRESSION_TABLE:
        return generate_table(codegen, expression);
    case EXPRESSION_FIELD:
    case EXPRESSION_INDEX:
        return generate_access(codegen, expression, false);
    }
    return NULL;
}

static LLVMValueRef generate_expression(Codegen *codegen, const Expression *expression) {
    LLVMValueRef value = generate_unconverted(codegen, expression);
    if (converts_any(expression)) {
        return expression->type->kind == TYPE_ANY ? convert_from_any(codegen, expression, value)
                                                  : convert_to_any(codegen, expression, value);
    }
    return expression->converted != NULL ? convert_to_optional(codegen, expression, value)
                                         : value;
}

// --- Instructions ---

static void generate_block(Codegen *codegen, Statement *statement);

// Réserve une case en mémoire et y range sa première valeur.
static LLVMValueRef create_slot(Codegen *codegen, LLVMTypeRef type,
                                LLVMValueRef value, const char *name) {
    LLVMValueRef slot = reserve_stack(codegen, type, name);
    LLVMBuildStore(codegen->builder, value, slot);
    return slot;
}

// value doit être possédée, sauf si variable->is_lent.
static void create_variable(Codegen *codegen, Variable *variable, LLVMValueRef value) {
    variable->storage = create_slot(codegen, llvm_type(codegen, variable->type),
                                    value, "variable");
    LLVMSetValueName2(variable->storage, variable->name.start, variable->name.length);
    codegen->variables = variable;
}

static void generate_if(Codegen *codegen, Statement *statement) {
    LLVMValueRef condition = generate_expression(codegen, statement->value);
    LLVMBasicBlockRef then_block = new_block(codegen, "then");
    LLVMBasicBlockRef else_block = new_block(codegen, "else");
    LLVMBasicBlockRef end = new_block(codegen, "end_if");
    LLVMBuildCondBr(codegen->builder, condition, then_block, else_block);

    continue_in(codegen, then_block);
    generate_block(codegen, statement->body);
    if (!block_is_finished(codegen)) {
        LLVMBuildBr(codegen->builder, end);
    }

    // Sans else, ce bloc ne contient que le saut vers la fin.
    continue_in(codegen, else_block);
    generate_block(codegen, statement->else_body);
    if (!block_is_finished(codegen)) {
        LLVMBuildBr(codegen->builder, end);
    }
    continue_in(codegen, end);
}

// Ce qu'un break doit savoir de la boucle où il se trouve.
typedef struct {
    LLVMBasicBlockRef end;
    Variable *variables;
} Loop;

// Début du corps d'une boucle. Renvoie la boucle extérieure, à rendre à leave_loop.
static Loop enter_loop(Codegen *codegen, LLVMBasicBlockRef end) {
    Loop outer = {codegen->loop_end, codegen->loop_variables};
    codegen->loop_end = end;
    codegen->loop_variables = codegen->variables;
    return outer;
}

// Fin du corps : libère les variables créées depuis enter_loop, puis saute à next.
static void leave_loop(Codegen *codegen, Loop outer, LLVMBasicBlockRef next) {
    if (!block_is_finished(codegen)) {
        release_variables(codegen, codegen->loop_variables);
        LLVMBuildBr(codegen->builder, next);
    }
    codegen->variables = codegen->loop_variables;
    codegen->loop_end = outer.end;
    codegen->loop_variables = outer.variables;
}

static void generate_loop_body(Codegen *codegen, Statement *body,
                               LLVMBasicBlockRef next, LLVMBasicBlockRef end) {
    Loop outer = enter_loop(codegen, end);
    generate_block(codegen, body);
    leave_loop(codegen, outer, next);
}

static void generate_while(Codegen *codegen, Statement *statement) {
    LLVMBasicBlockRef condition_block = new_block(codegen, "while");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBasicBlockRef end = new_block(codegen, "end_while");
    LLVMBuildBr(codegen->builder, condition_block);

    continue_in(codegen, condition_block);
    LLVMValueRef condition = generate_expression(codegen, statement->value);
    LLVMBuildCondBr(codegen->builder, condition, body, end);

    continue_in(codegen, body);
    generate_loop_body(codegen, statement->body, condition_block, end);
    continue_in(codegen, end);
}

// Lit une valeur de la table parcourue par un for ... in. Le résultat est possédé, car le
// corps de la boucle peut retirer cette valeur.
static LLVMValueRef load_loop_value(Codegen *codegen, const Variable *variable,
                                    LLVMValueRef address) {
    LLVMValueRef value = LLVMBuildLoad2(
        codegen->builder, llvm_type(codegen, variable->type), address, "value");
    if (is_counted(variable->type)) {
        retain(codegen, value);
    }
    return value;
}

// first est la valeur de la première variable, second l'adresse de celle de la seconde.
static void generate_each_body(Codegen *codegen, Statement *statement, LLVMValueRef first,
                               LLVMValueRef second, LLVMBasicBlockRef next,
                               LLVMBasicBlockRef end) {
    Loop outer = enter_loop(codegen, end);
    create_variable(codegen, &statement->variable, first);
    if (statement->element.name.length > 0) {
        create_variable(codegen, &statement->element,
                        load_loop_value(codegen, &statement->element, second));
    }
    generate_block(codegen, statement->body);
    leave_loop(codegen, outer, next);
}

// for i, valeur in ipairs(t). La longueur est relue à chaque tour : le corps peut ajouter ou
// retirer des cases.
static void generate_ipairs(Codegen *codegen, Statement *statement, LLVMBasicBlockRef end) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef position =
        create_slot(codegen, codegen->int_type, int_constant(codegen, 0), "position");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBuildBr(builder, next);

    continue_in(codegen, next);
    LLVMValueRef table = LLVMBuildLoad2(builder, codegen->object_type,
                                        statement->collection.storage, "table");
    LLVMValueRef index = LLVMBuildLoad2(builder, codegen->int_type, position, "index");
    index = LLVMBuildAdd(builder, index, int_constant(codegen, 1), "index");
    LLVMBuildStore(builder, index, position);

    LLVMValueRef element;
    const Type *type = statement->collection.type;
    if (type->kind == TYPE_ARRAY) {
        LLVMBuildCondBr(builder, is_outside(codegen, table, index), end, body);
        continue_in(codegen, body);
        element = element_address(codegen, type, table, index);
    } else { // Un any : on s'arrête à la première clé absente.
        LLVMValueRef arguments[] = {table, index,
                                    LLVMConstInt(codegen->bool_type, false, false)};
        element = call_function(codegen, codegen->dictionary_find, arguments, 3);
        LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, element, "is_end"), end, body);
        continue_in(codegen, body);
    }
    generate_each_body(codegen, statement, index, element, next, end);
}

// for clé, valeur in pairs(d). Ajouter une clé pourrait changer toutes les positions :
// c'est une erreur, comme en Lua où le résultat est imprévisible.
static void generate_pairs(Codegen *codegen, Statement *statement, LLVMBasicBlockRef end) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef dictionary = LLVMBuildLoad2(builder, codegen->object_type,
                                             statement->collection.storage, "dictionary");
    LLVMValueRef before = load_dictionary_field(codegen, dictionary, DICTIONARY_ADDITIONS);
    LLVMValueRef position =
        create_slot(codegen, codegen->int_type, int_constant(codegen, 0), "position");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef body = new_block(codegen, "body");
    LLVMBuildBr(builder, next);

    continue_in(codegen, next);
    LLVMValueRef now = load_dictionary_field(codegen, dictionary, DICTIONARY_ADDITIONS);
    fail_if(codegen, compare(codegen, LLVMIntNE, before, now), codegen->added_key_error,
            statement->token);
    LLVMValueRef arguments[] = {dictionary, position};
    LLVMValueRef entry = call_function(codegen, codegen->dictionary_next, arguments, 2);
    LLVMBuildCondBr(builder, LLVMBuildIsNull(builder, entry, "is_end"), end, body);

    // Entry commence par la clé, suivie de la valeur : 8 octets chacune.
    continue_in(codegen, body);
    LLVMValueRef one = int_constant(codegen, 1);
    LLVMValueRef value = LLVMBuildGEP2(builder, codegen->int_type, entry, &one, 1, "value");
    LLVMValueRef key = statement->variable.type->kind == TYPE_ANY
                           ? call_function(codegen, codegen->any_from_key, &entry, 1)
                           : load_loop_value(codegen, &statement->variable, entry);
    generate_each_body(codegen, statement, key, value, next, end);
}

static void generate_for_each(Codegen *codegen, Statement *statement) {
    Variable *outer = codegen->variables;
    // Une variable cachée garde la table en vie, et la rend même après une erreur.
    create_variable(codegen, &statement->collection,
                    generate_owned(codegen, statement->value));
    LLVMBasicBlockRef end = new_block(codegen, "end_for");
    if (statement->token.length == strlen("ipairs")) {
        generate_ipairs(codegen, statement, end);
    } else {
        generate_pairs(codegen, statement, end);
    }
    continue_in(codegen, end);
    release_variables(codegen, outer);
    codegen->variables = outer;
}

// Bornes d'un for, calculées une seule fois avant la boucle.
typedef struct {
    LLVMValueRef start;
    LLVMValueRef step;
    LLVMValueRef runs;      // bool : y a-t-il au moins un tour ?
    LLVMValueRef remaining; // Nombre de tours après le premier.
} ForBounds;

// Compter les tours évite de tester i <= limite : quand la limite est le plus
// grand int, i devrait la dépasser pour sortir, et déborderait.
static ForBounds generate_for_bounds(Codegen *codegen, const Statement *statement) {
    LLVMBuilderRef builder = codegen->builder;
    LLVMValueRef zero = int_constant(codegen, 0);
    ForBounds bounds;
    bounds.start = generate_expression(codegen, statement->value);
    LLVMValueRef limit = generate_expression(codegen, statement->limit);
    bounds.step = int_constant(codegen, 1);
    if (statement->step != NULL) {
        bounds.step = generate_expression(codegen, statement->step);
        LLVMValueRef is_zero = compare(codegen, LLVMIntEQ, bounds.step, zero);
        fail_if(codegen, is_zero, codegen->step_error, statement->step->token);
    }

    LLVMValueRef goes_up = compare(codegen, LLVMIntSGT, bounds.step, zero);
    LLVMValueRef low = LLVMBuildSelect(builder, goes_up, bounds.start, limit, "low");
    LLVMValueRef high = LLVMBuildSelect(builder, goes_up, limit, bounds.start, "high");
    bounds.runs = compare(codegen, LLVMIntSLE, low, high);

    // Ces valeurs sont lues sans signe (UDiv), donc jusqu'à 2^64 : l'écart entre
    // le plus petit et le plus grand int y tient.
    LLVMValueRef distance = LLVMBuildSub(builder, high, low, "distance");
    LLVMValueRef opposite = LLVMBuildSub(builder, zero, bounds.step, "opposite");
    LLVMValueRef stride = LLVMBuildSelect(builder, goes_up, bounds.step, opposite, "stride");
    bounds.remaining = LLVMBuildUDiv(builder, distance, stride, "remaining");
    return bounds;
}

static void generate_for(Codegen *codegen, Statement *statement) {
    LLVMBuilderRef builder = codegen->builder;
    ForBounds bounds = generate_for_bounds(codegen, statement);
    Variable *outer = codegen->variables;
    LLVMValueRef remaining =
        create_slot(codegen, codegen->int_type, bounds.remaining, "remaining");
    create_variable(codegen, &statement->variable, bounds.start);

    LLVMBasicBlockRef body = new_block(codegen, "for");
    LLVMBasicBlockRef next = new_block(codegen, "next");
    LLVMBasicBlockRef advance = new_block(codegen, "advance");
    LLVMBasicBlockRef end = new_block(codegen, "end_for");
    LLVMBuildCondBr(builder, bounds.runs, body, end);

    continue_in(codegen, body);
    generate_loop_body(codegen, statement->body, next, end);

    continue_in(codegen, next);
    LLVMValueRef left = LLVMBuildLoad2(builder, codegen->int_type, remaining, "left");
    LLVMValueRef is_last = compare(codegen, LLVMIntEQ, left, int_constant(codegen, 0));
    LLVMBuildCondBr(builder, is_last, end, advance);

    continue_in(codegen, advance);
    LLVMBuildStore(builder, LLVMBuildSub(builder, left, int_constant(codegen, 1), "left"),
                   remaining);
    LLVMValueRef counter = LLVMBuildLoad2(builder, codegen->int_type,
                                          statement->variable.storage, "counter");
    LLVMBuildStore(builder, LLVMBuildAdd(builder, counter, bounds.step, "counter"),
                   statement->variable.storage);
    LLVMBuildBr(builder, body);
    continue_in(codegen, end);
    codegen->variables = outer; // Le compteur n'existe plus.
}

// Le texte est par exemple « requires n > 0 ».
static LLVMValueRef contract_text(Codegen *codegen, const Contract *contract) {
    const char *keyword = token_kind_name(contract->keyword.kind);
    size_t size = strlen(keyword) + 1 + contract->text.length + 1;
    char *text = allocate(size);
    snprintf(text, size, "%s %.*s", keyword, (int)contract->text.length,
             contract->text.start);
    LLVMValueRef constant = c_text_constant(codegen, text);
    free(text);
    return constant;
}

// Vérifie tous les contrats de la fonction qui commencent par keyword.
static void generate_contracts(Codegen *codegen, TokenKind keyword) {
    for (const Contract *contract = codegen->source->contracts; contract != NULL;
         contract = contract->next) {
        if (codegen->checks_contracts && contract->keyword.kind == keyword) {
            LLVMValueRef condition = generate_expression(codegen, contract->condition);
            LLVMValueRef broken = LLVMBuildNot(codegen->builder, condition, "broken");
            LLVMValueRef text = contract_text(codegen, contract);
            fail_with_details_if(codegen, broken, codegen->contract_error, contract->start,
                                 &text, 1);
        }
    }
}

// Vérifie les ensures juste avant de renvoyer value, que l'on possède.
static void generate_ensures(Codegen *codegen, LLVMValueRef value) {
    Variable *result = &codegen->source->result;
    if (!codegen->checks_contracts || result->type == NULL) {
        return; // Aucun ensures.
    }
    result->storage = create_slot(codegen, llvm_type(codegen, result->type), value, "result");
    bool must_hold = is_counted(result->type);
    if (must_hold) {
        hold(codegen, value);
    }
    generate_contracts(codegen, TOKEN_ENSURES);
    if (must_hold) {
        let_go(codegen);
    }
}

static void generate_return(Codegen *codegen, const Statement *statement) {
    if (statement->value == NULL) {
        generate_contracts(codegen, TOKEN_ENSURES);
        release_variables(codegen, NULL);
        LLVMBuildRetVoid(codegen->builder);
        return;
    }
    // D'abord le résultat : il peut venir d'une variable libérée juste après.
    LLVMValueRef value = generate_owned(codegen, statement->value);
    generate_ensures(codegen, value);
    release_variables(codegen, NULL);
    LLVMBuildRet(codegen->builder, value);
}

static void generate_break(Codegen *codegen) {
    release_variables(codegen, codegen->loop_variables);
    LLVMBuildBr(codegen->builder, codegen->loop_end);
}

static void generate_assign_field(Codegen *codegen, const Expression *place,
                                  const Expression *new_value) {
    Operand owner = generate_operand(codegen, place->left, !contains_call(new_value));
    LLVMValueRef value = generate_owned(codegen, new_value);
    replace_value(codegen, place->type,
                  field_address(codegen, place->left->type->structure, owner.value,
                                place->field),
                  field_content(codegen, place->field, value));
    release_operand(codegen, owner);
}

// t[i] = valeur. Si la case n'existe pas, runtime.c l'ajoute ou signale une erreur.
static void set_element(Codegen *codegen, const Expression *place, LLVMValueRef array,
                        LLVMValueRef index, LLVMValueRef value) {
    const Type *array_type = place->left->type;
    LLVMBasicBlockRef append = new_block(codegen, "append");
    LLVMBasicBlockRef store = new_block(codegen, "store");
    LLVMBuildCondBr(codegen->builder, is_outside(codegen, array, index), append, store);

    continue_in(codegen, append);
    LLVMValueRef others[] = {array, index, element_size(codegen, array_type)};
    call_with_position(codegen, codegen->array_append, place->token, others, 3);
    leave_if_failed(codegen);
    LLVMBuildBr(codegen->builder, store);

    // Une case ajoutée contient des zéros, donc nil : la remplacer ne libère rien.
    continue_in(codegen, store);
    replace_value(codegen, place->type, element_address(codegen, array_type, array, index),
                  value);
}

static void generate_assign_index(Codegen *codegen, const Expression *place,
                                  const Expression *new_value) {
    bool used_now = !contains_call(place->right) && !contains_call(new_value);
    Operand array = generate_operand(codegen, place->left, used_now);
    LLVMValueRef index = generate_expression(codegen, place->right);
    if (new_value->kind == EXPRESSION_NIL) {
        LLVMValueRef others[] = {array.value, index};
        call_with_position(codegen, codegen->array_remove, place->token, others, 2);
        leave_if_failed(codegen);
    } else {
        LLVMValueRef value = generate_owned(codegen, new_value);
        bool must_hold = is_counted(place->type); // Ajouter une case peut échouer.
        if (must_hold) {
            hold(codegen, value);
        }
        set_element(codegen, place, array.value, index, value);
        if (must_hold) {
            let_go(codegen);
        }
    }
    release_operand(codegen, array);
}

// d[clé] = valeur, ou d[clé] = nil pour retirer la clé. De même pour x.nom si x est un any.
static void generate_assign_entry(Codegen *codegen, const Expression *place,
                                  const Expression *new_value) {
    const Type *type = ast_value_type(place->left);
    bool calls = contains_call(new_value);
    Operand dictionary =
        generate_operand(codegen, place->left, !calls && !contains_call(place->right));
    Key key = generate_access_key(codegen, place, !calls);
    if (new_value->kind == EXPRESSION_NIL) {
        LLVMValueRef arguments[] = {dictionary.value, key.bits, key.is_string};
        call_function(codegen, codegen->dictionary_remove, arguments, 3);
    } else {
        set_entry(codegen, type, dictionary.value, key,
                  generate_owned(codegen, new_value));
    }
    release_operand(codegen, key.operand);
    release_operand(codegen, dictionary);
}

static void generate_assign(Codegen *codegen, const Statement *statement) {
    const Expression *place = statement->place;
    if (place->kind == EXPRESSION_VARIABLE) {
        replace_value(codegen, place->variable->type, place->variable->storage,
                      generate_owned(codegen, statement->value));
    } else if (ast_value_type(place->left)->kind == TYPE_DICTIONARY) {
        generate_assign_entry(codegen, place, statement->value);
    } else if (place->kind == EXPRESSION_FIELD) {
        generate_assign_field(codegen, place, statement->value);
    } else {
        generate_assign_index(codegen, place, statement->value);
    }
}

static void generate_ignored_call(Codegen *codegen, const Expression *call) {
    LLVMValueRef result = generate_call(codegen, call);
    if (is_counted(call->type)) {
        release(codegen, result);
    }
}

// Donne value à une variable de pcall, ou la rend si l'auteur n'a pas nommé celle-ci.
static void keep_or_release(Codegen *codegen, Variable *variable, const Type *type,
                            LLVMValueRef value) {
    if (variable->name.length > 0) {
        create_variable(codegen, variable, value);
    } else if (is_counted(type)) {
        release(codegen, value);
    }
}

// local ok, result, message = pcall(f, a, b). En cas d'erreur, f a déjà rendu ses objets et
// renvoyé des zéros : nil pour un objet. Une erreur dans le calcul des arguments n'est pas
// rattrapée, comme en Lua.
static void generate_pcall(Codegen *codegen, Statement *statement) {
    const Expression *call = statement->value;
    Arguments arguments = generate_arguments(codegen, call);
    call_function(codegen, codegen->begin_pcall, NULL, 0);
    LLVMValueRef result = call_function(codegen, call->function->code, arguments.values,
                                        arguments.count);
    LLVMValueRef message = call_function(codegen, codegen->end_pcall, NULL, 0);
    release_arguments(codegen, arguments);

    LLVMValueRef ok = LLVMBuildIsNull(codegen->builder, message, "ok");
    const Type *type = call->type;
    if (type->kind != TYPE_NOTHING && type->kind != TYPE_OPTIONAL && !is_counted(type)) {
        LLVMValueRef empty = LLVMConstNull(optional_type(codegen, llvm_type(codegen, type)));
        result = LLVMBuildInsertValue(codegen->builder, empty, result, 1, "result");
        result = LLVMBuildInsertValue(codegen->builder, result, ok, 0, "result");
    }
    keep_or_release(codegen, &statement->variable, &type_bool, ok);
    keep_or_release(codegen, &statement->pcall_result, type, result);
    keep_or_release(codegen, &statement->pcall_message, &type_string, message);
}

static void generate_statement(Codegen *codegen, Statement *statement) {
    switch (statement->kind) {
    case STATEMENT_LOCAL:
        create_variable(codegen, &statement->variable,
                        generate_owned(codegen, statement->value));
        break;
    case STATEMENT_PCALL:
        generate_pcall(codegen, statement);
        break;
    case STATEMENT_ASSIGN:
        generate_assign(codegen, statement);
        break;
    case STATEMENT_CALL:
        generate_ignored_call(codegen, statement->value);
        break;
    case STATEMENT_IF:
        generate_if(codegen, statement);
        break;
    case STATEMENT_WHILE:
        generate_while(codegen, statement);
        break;
    case STATEMENT_FOR:
        generate_for(codegen, statement);
        break;
    case STATEMENT_FOR_EACH:
        generate_for_each(codegen, statement);
        break;
    case STATEMENT_BREAK:
        generate_break(codegen);
        break;
    case STATEMENT_RETURN:
        generate_return(codegen, statement);
        break;
    }
}

static void generate_block(Codegen *codegen, Statement *statement) {
    Variable *outer = codegen->variables;
    for (; statement != NULL; statement = statement->next) {
        generate_statement(codegen, statement);
    }
    // Un return ou un break a déjà libéré les variables avant de sauter.
    if (!block_is_finished(codegen)) {
        release_variables(codegen, outer);
    }
    codegen->variables = outer;
}

// --- Fonctions ---

// Un bool tient sur 1 bit pour LLVM, mais sur un octet entier pour le C. Sans
// l'attribut zeroext, les 7 autres bits pourraient valoir n'importe quoi. À appeler
// pour toute fonction écrite en C.
static void extend_bools(const Codegen *codegen, LLVMValueRef function,
                         const LLVMTypeRef *parameters, unsigned count) {
    const char *name = "zeroext";
    unsigned kind = LLVMGetEnumAttributeKindForName(name, strlen(name));
    LLVMAttributeRef attribute = LLVMCreateEnumAttribute(codegen->context, kind, 0);
    for (unsigned i = 0; i < count; i++) {
        if (parameters[i] == codegen->bool_type) {
            // Le numéro 0 désigne le résultat : les paramètres commencent à 1.
            LLVMAddAttributeAtIndex(function, i + 1, attribute);
        }
    }
}

// Déclare une fonction Azur sans son corps, pour pouvoir l'appeler avant sa
// définition.
static void declare_function(Codegen *codegen, Function *function) {
    unsigned count = 0;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        count++;
    }

    LLVMTypeRef *types = allocate(count * sizeof(LLVMTypeRef));
    unsigned index = 0;
    for (const Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        types[index] = llvm_type(codegen, parameter->type);
        index++;
    }

    LLVMTypeRef result_type = function->return_type != NULL
                                  ? llvm_type(codegen, function->return_type)
                                  : codegen->nothing_type;
    LLVMTypeRef type = LLVMFunctionType(result_type, types, count, false);
    char *name = binary_name(function);
    // Une fonction C peut être déclarée dans plusieurs fichiers.
    LLVMValueRef existing =
        ast_is_extern(function) ? LLVMGetNamedFunction(codegen->module, name) : NULL;
    function->code =
        existing != NULL ? existing : LLVMAddFunction(codegen->module, name, type);
    // Une fonction interne n'est pas visible hors du programme : LLVM peut la fusionner
    // avec ses appels, ou la retirer.
    if (ast_is_extern(function)) {
        extend_bools(codegen, function->code, types, count);
    } else {
        // LLVM changerait « return f(n) » en boucle : une récursion infinie tournerait
        // alors sans fin, au lieu de s'arrêter avec l'erreur E0210.
        const char *attribute = "disable-tail-calls";
        LLVMAddAttributeAtIndex(function->code, LLVMAttributeFunctionIndex,
                                LLVMCreateStringAttribute(codegen->context, attribute,
                                                          strlen(attribute), "true", 4));
        LLVMSetLinkage(function->code, LLVMInternalLinkage);
    }
    free(name);
    free(types);
}

// Un objet reçu en argument est prêté. S'il est remplacé dans la fonction, la
// variable doit posséder ce qu'elle contient, comme un local.
static void create_parameter(Codegen *codegen, Variable *variable, LLVMValueRef value) {
    variable->is_lent = !variable->is_assigned;
    if (is_counted(variable->type) && !variable->is_lent) {
        retain(codegen, value);
    }
    create_variable(codegen, variable, value);
}

static void generate_function(Codegen *codegen, Function *function) {
    codegen->file_name = function->module->file_name;
    codegen->function = function->code;
    codegen->source = function;
    codegen->failure = NULL; // Il appartient à la fonction précédente.
    continue_in(codegen, new_block(codegen, "entry"));

    // Un paramètre est modifiable comme un local : il a donc aussi sa case.
    codegen->variables = NULL;
    unsigned index = 0;
    for (Parameter *parameter = function->parameters; parameter != NULL;
         parameter = parameter->next) {
        create_parameter(codegen, &parameter->variable,
                         LLVMGetParam(codegen->function, index));
        index++;
    }

    generate_contracts(codegen, TOKEN_REQUIRES);
    generate_block(codegen, function->body);
    if (block_is_finished(codegen)) {
        return;
    }
    if (function->return_type != NULL) {
        // Après un if dont toutes les branches font return. Le vérificateur
        // garantit que l'exécution n'arrive jamais ici.
        LLVMBuildUnreachable(codegen->builder);
    } else {
        generate_contracts(codegen, TOKEN_ENSURES);
        release_variables(codegen, NULL); // Il ne reste que les paramètres.
        LLVMBuildRetVoid(codegen->builder);
    }
}

// --- Locaux de fichier ---

static void declare_globals(Codegen *codegen, Statement *global) {
    for (; global != NULL; global = global->next) {
        Variable *variable = &global->variable;
        LLVMTypeRef type = llvm_type(codegen, variable->type);
        // Le point évite un conflit avec un nom du runtime ou du C, comme azur_start.
        size_t size = strlen(".global.") + variable->name.length + 1;
        char *name = allocate(size);
        snprintf(name, size, ".global.%.*s", (int)variable->name.length, variable->name.start);
        LLVMValueRef storage = LLVMAddGlobal(codegen->module, type, name);
        free(name);
        LLVMSetInitializer(storage, LLVMConstNull(type));
        LLVMSetLinkage(storage, LLVMInternalLinkage);
        variable->storage = storage;
    }
}

// Un module importé peut avoir lui aussi une fonction main, qui ne sert qu'à lui.
static LLVMValueRef main_function(const Program *program) {
    const Function *function = ast_main_module(program)->functions;
    while (function->receiver != NULL || function->name.length != strlen("main") ||
           memcmp(function->name.start, "main", strlen("main")) != 0) {
        function = function->next; // Le vérificateur garantit qu'elle existe.
    }
    return function->code;
}

// Produit azur_start, que runtime.c appelle : elle calcule les locaux de fichier, lance
// le main du programme, puis libère ces locaux.
static void generate_start(Codegen *codegen, const Program *program) {
    LLVMTypeRef type = LLVMFunctionType(codegen->nothing_type, NULL, 0, false);
    codegen->function = LLVMAddFunction(codegen->module, "azur_start", type);
    codegen->variables = NULL;
    codegen->failure = NULL;
    continue_in(codegen, new_block(codegen, "entry"));

    for (const Module *module = program->modules; module != NULL; module = module->next) {
        codegen->file_name = module->file_name;
        for (const Statement *global = module->globals; global != NULL;
             global = global->next) {
            LLVMBuildStore(codegen->builder, generate_owned(codegen, global->value),
                           global->variable.storage);
        }
    }
    call_function(codegen, main_function(program), NULL, 0);
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        for (const Statement *global = module->globals; global != NULL;
             global = global->next) {
            if (is_counted(global->variable.type)) {
                release(codegen, LLVMBuildLoad2(codegen->builder, codegen->object_type,
                                                global->variable.storage, "object"));
            }
        }
    }
    LLVMBuildRetVoid(codegen->builder);
}

// --- Module ---

static LLVMValueRef declare_runtime_function(Codegen *codegen, const char *name,
                                             LLVMTypeRef result, LLVMTypeRef *parameters,
                                             unsigned count) {
    LLVMTypeRef type = LLVMFunctionType(result, parameters, count, false);
    LLVMValueRef function = LLVMAddFunction(codegen->module, name, type);
    extend_bools(codegen, function, parameters, count);
    return function;
}

// Fonction à un seul argument, sans résultat.
static LLVMValueRef declare_action(Codegen *codegen, const char *name, LLVMTypeRef type) {
    return declare_runtime_function(codegen, name, codegen->nothing_type, &type, 1);
}

// Fonction qui peut signaler une erreur, à appeler avec call_with_position. others
// contient les types des paramètres après le fichier, la ligne et la colonne.
static LLVMValueRef declare_with_position(Codegen *codegen, const char *name,
                                          LLVMTypeRef result,
                                          const LLVMTypeRef *others, unsigned count) {
    LLVMTypeRef parameters[3 + MAX_OTHER_ARGUMENTS] = {
        LLVMPointerTypeInContext(codegen->context, 0), // Le nom du fichier.
        codegen->int_type,
        codegen->int_type,
    };
    for (unsigned i = 0; i < count; i++) {
        parameters[3 + i] = others[i];
    }
    return declare_runtime_function(codegen, name, result, parameters, 3 + count);
}

static LLVMValueRef declare_error(Codegen *codegen, const char *name) {
    return declare_with_position(codegen, name, codegen->nothing_type, NULL, 0);
}

static void declare_array_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef fields[ARRAY_FIELDS] = {integer, codegen->object_type, integer, integer,
                                        LLVMPointerTypeInContext(codegen->context, 0)};
    codegen->array_layout =
        LLVMStructTypeInContext(codegen->context, fields, ARRAY_FIELDS, false);

    LLVMTypeRef creation[] = {integer, integer, codegen->bool_type};
    LLVMTypeRef change[] = {codegen->object_type, integer, integer};
    LLVMTypeRef outside[] = {integer, integer};
    codegen->new_array = declare_runtime_function(codegen, "azur_rt_new_array",
                                                  codegen->object_type, creation, 3);
    codegen->array_append =
        declare_with_position(codegen, "azur_rt_array_append", codegen->nothing_type, change, 3);
    codegen->array_remove =
        declare_with_position(codegen, "azur_rt_array_remove", codegen->nothing_type, change, 2);
    codegen->outside_error = declare_with_position(codegen, "azur_rt_outside", codegen->nothing_type, outside, 2);
}

static void declare_dictionary_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef address = LLVMPointerTypeInContext(codegen->context, 0);
    LLVMTypeRef fields[DICTIONARY_FIELDS] = {integer, object, integer, integer};
    codegen->dictionary_layout =
        LLVMStructTypeInContext(codegen->context, fields, DICTIONARY_FIELDS, false);

    LLVMTypeRef with_key[] = {object, integer, codegen->bool_type, object};
    LLVMTypeRef with_position[] = {object, address};
    codegen->new_dictionary =
        declare_runtime_function(codegen, "azur_rt_new_dictionary", object, &codegen->bool_type, 1);
    codegen->dictionary_find =
        declare_runtime_function(codegen, "azur_rt_dictionary_find", address, with_key, 3);
    codegen->dictionary_add =
        declare_runtime_function(codegen, "azur_rt_dictionary_add", address, with_key, 3);
    codegen->dictionary_remove = declare_runtime_function(
        codegen, "azur_rt_dictionary_remove", codegen->nothing_type, with_key, 3);
    codegen->set_any = declare_runtime_function(
        codegen, "azur_rt_dictionary_set_any", codegen->nothing_type, with_key, 4);
    codegen->dictionary_next = declare_runtime_function(
        codegen, "azur_rt_dictionary_next", address, with_position, 2);
    codegen->added_key_error = declare_error(codegen, "azur_rt_added_key");
}

// Les fonctions azur_rt_any_from_... : une valeur donne un any.
static LLVMValueRef declare_any_from(Codegen *codegen, const char *name, LLVMTypeRef value) {
    return declare_runtime_function(codegen, name, codegen->object_type, &value, 1);
}

// Fonction qui reçoit un any et peut signaler une erreur.
static LLVMValueRef declare_any_check(Codegen *codegen, const char *name, LLVMTypeRef result) {
    return declare_with_position(codegen, name, result, &codegen->object_type, 1);
}

static void declare_any_functions(Codegen *codegen) {
    LLVMTypeRef integer = codegen->int_type;
    LLVMTypeRef boolean = codegen->bool_type;
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef two_objects[] = {object, object};
    codegen->any_from_int = declare_any_from(codegen, "azur_rt_any_from_int", integer);
    codegen->any_from_float =
        declare_any_from(codegen, "azur_rt_any_from_float", codegen->float_type);
    codegen->any_from_bool = declare_any_from(codegen, "azur_rt_any_from_bool", boolean);
    codegen->any_from_string = declare_any_from(codegen, "azur_rt_any_from_string", object);
    codegen->any_from_table = declare_any_from(codegen, "azur_rt_any_from_table", object);
    codegen->any_from_key = declare_any_from(codegen, "azur_rt_any_from_key", object);
    codegen->any_to_int = declare_any_check(codegen, "azur_rt_any_to_int", integer);
    codegen->any_to_float =
        declare_any_check(codegen, "azur_rt_any_to_float", codegen->float_type);
    codegen->any_to_bool = declare_any_check(codegen, "azur_rt_any_to_bool", boolean);
    codegen->any_to_string = declare_any_check(codegen, "azur_rt_any_to_string", object);
    codegen->any_to_table = declare_any_check(codegen, "azur_rt_any_to_table", object);
    codegen->any_length = declare_any_check(codegen, "azur_rt_any_length", integer);
    codegen->any_check_key =
        declare_any_check(codegen, "azur_rt_any_check_key", codegen->nothing_type);
    codegen->any_key =
        declare_runtime_function(codegen, "azur_rt_any_key", integer, &object, 1);
    codegen->any_is_string =
        declare_runtime_function(codegen, "azur_rt_any_is_string", boolean, &object, 1);
    codegen->any_equal =
        declare_runtime_function(codegen, "azur_rt_any_equal", boolean, two_objects, 2);
    codegen->any_type =
        declare_runtime_function(codegen, "azur_rt_any_type", object, &object, 1);
    codegen->string_from_any =
        declare_runtime_function(codegen, "azur_rt_string_from_any", object, &object, 1);
    codegen->print_any = declare_action(codegen, "azur_rt_print_any", object);
}

static void declare_string_functions(Codegen *codegen) {
    LLVMTypeRef string = codegen->object_type;
    LLVMTypeRef two_strings[] = {string, string};
    LLVMTypeRef parts[] = {string, codegen->int_type}; // Une liste et sa longueur.

    codegen->print_string = declare_action(codegen, "azur_rt_print_string", string);
    codegen->string_from_int = declare_runtime_function(
        codegen, "azur_rt_string_from_int", string, &codegen->int_type, 1);
    codegen->string_from_float = declare_runtime_function(
        codegen, "azur_rt_string_from_float", string, &codegen->float_type, 1);
    codegen->string_from_bool = declare_runtime_function(
        codegen, "azur_rt_string_from_bool", string, &codegen->bool_type, 1);
    codegen->string_length = declare_runtime_function(
        codegen, "azur_rt_string_length", codegen->int_type, &string, 1);
    codegen->string_equal = declare_runtime_function(
        codegen, "azur_rt_string_equal", codegen->bool_type, two_strings, 2);
    codegen->string_from_c = declare_runtime_function(
        codegen, "azur_rt_string_from_c", string, &string, 1);
    codegen->concatenate = declare_runtime_function(
        codegen, "azur_rt_concatenate", string, parts, 2);
}

static void declare_object_functions(Codegen *codegen) {
    LLVMTypeRef object = codegen->object_type;
    LLVMTypeRef drop_types[] = {object, object};
    LLVMTypeRef creation_types[] = {codegen->int_type, object};

    codegen->destroy = declare_action(codegen, "azur_rt_destroy", object);
    codegen->cold_release = declare_action(codegen, "azur_rt_release", object);
    codegen->weak_from =
        declare_runtime_function(codegen, "azur_rt_weak_from", object, &object, 1);
    codegen->weak_target =
        declare_runtime_function(codegen, "azur_rt_weak_target", object, &object, 1);
    codegen->forget_target = declare_runtime_function(
        codegen, "azur_rt_forget_target", codegen->nothing_type, drop_types, 2);
    codegen->drop = declare_runtime_function(codegen, "azur_rt_drop",
                                             codegen->nothing_type, drop_types, 2);
    codegen->new_object = declare_runtime_function(codegen, "azur_rt_new_object", object,
                                                   creation_types, 2);
}

static void declare_pcall_functions(Codegen *codegen) {
    LLVMTypeRef byte = LLVMInt8TypeInContext(codegen->context); // Un bool du C.
    codegen->has_failed = LLVMAddGlobal(codegen->module, byte, "azur_rt_has_failed");
    codegen->user_error =
        declare_with_position(codegen, "azur_rt_error", codegen->nothing_type, &codegen->object_type, 1);
    codegen->contract_error =
        declare_with_position(codegen, "azur_rt_contract", codegen->nothing_type, &codegen->object_type, 1);
    codegen->begin_pcall = declare_runtime_function(codegen, "azur_rt_begin_pcall",
                                                    codegen->nothing_type, NULL, 0);
    codegen->end_pcall = declare_runtime_function(codegen, "azur_rt_end_pcall",
                                                  codegen->object_type, NULL, 0);
}

// Ces déclarations doivent rester identiques à celles de runtime.c.
static void declare_runtime(Codegen *codegen) {
    codegen->print_int = declare_action(codegen, "azur_rt_print_int", codegen->int_type);
    codegen->print_float =
        declare_action(codegen, "azur_rt_print_float", codegen->float_type);
    codegen->print_bool = declare_action(codegen, "azur_rt_print_bool", codegen->bool_type);

    declare_object_functions(codegen);
    declare_string_functions(codegen);
    declare_array_functions(codegen);
    declare_dictionary_functions(codegen);
    declare_any_functions(codegen);

    codegen->overflow_error = declare_error(codegen, "azur_rt_overflow");
    codegen->division_error = declare_error(codegen, "azur_rt_division_by_zero");
    codegen->step_error = declare_error(codegen, "azur_rt_zero_step");
    codegen->conversion_error = declare_error(codegen, "azur_rt_conversion");
    codegen->c_int_error = declare_error(codegen, "azur_rt_c_int");
    declare_pcall_functions(codegen);
}

// Un module invalide vient toujours d'une faute dans ce fichier, pas du
// programme Azur. Sans ce contrôle, LLVM pourrait produire n'importe quoi.
static bool module_is_valid(const Codegen *codegen) {
    char *message = NULL;
    bool invalid = LLVMVerifyModule(codegen->module, LLVMReturnStatusAction, &message);
    if (invalid) {
        diagnostic_report_tool(DIAG_INTERNAL, message);
    }
    LLVMDisposeMessage(message);
    return !invalid;
}

void codegen_shutdown(void) {
    LLVMShutdown();
}

static void dispose_codegen(Codegen *codegen) {
    LLVMDisposeBuilder(codegen->builder);
    LLVMDisposeModule(codegen->module);
    LLVMContextDispose(codegen->context);
}

// Le prélude contient beaucoup de fonctions, dont la plupart ne servent pas.
static bool is_needed(const Function *function) {
    return !function->module->is_prelude || function->is_called;
}

static void declare_module(Codegen *codegen, Module *module) {
    module->file_name = c_text_constant(codegen, module->file);
    for (Structure *structure = module->structures; structure != NULL;
         structure = structure->next) {
        declare_structure(codegen, structure);
    }
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (is_needed(function)) {
            declare_function(codegen, function);
        }
    }
    declare_globals(codegen, module->globals);
}

static void generate_functions(Codegen *codegen, const Module *module) {
    for (Function *function = module->functions; function != NULL;
         function = function->next) {
        if (is_needed(function) && !ast_is_extern(function)) {
            generate_function(codegen, function);
        }
    }
}

// Traduit tout le programme et vérifie le résultat. En cas de succès,
// l'appelant doit appeler dispose_codegen.
static bool generate_module(Codegen *codegen, Program *program) {
    codegen->has_pcall = program->has_pcall;
    codegen->context = LLVMContextCreate();
    codegen->module = LLVMModuleCreateWithNameInContext("azur", codegen->context);
    codegen->builder = LLVMCreateBuilderInContext(codegen->context);
    codegen->int_type = LLVMInt64TypeInContext(codegen->context);
    codegen->float_type = LLVMDoubleTypeInContext(codegen->context);
    codegen->c_int_type = LLVMInt32TypeInContext(codegen->context);
    codegen->bool_type = LLVMInt1TypeInContext(codegen->context);
    codegen->object_type = LLVMPointerTypeInContext(codegen->context, 0);
    codegen->nothing_type = LLVMVoidTypeInContext(codegen->context);
    declare_runtime(codegen);
    generate_counting(codegen);

    for (Module *module = program->modules; module != NULL; module = module->next) {
        declare_module(codegen, module);
    }
    for (const Module *module = program->modules; module != NULL; module = module->next) {
        generate_functions(codegen, module);
    }
    generate_start(codegen, program);

    if (!module_is_valid(codegen)) {
        dispose_codegen(codegen);
        return false;
    }
    return true;
}

bool codegen_print_llvm(Program *program) {
    Codegen codegen = {.checks_contracts = true};
    if (!generate_module(&codegen, program)) {
        return false;
    }
    char *text = LLVMPrintModuleToString(codegen.module);
    fputs(text, stdout);
    LLVMDisposeMessage(text);
    dispose_codegen(&codegen);
    return true;
}

// --- Fichier objet ---

// Décrit la machine qui exécutera le programme : ici, celle du compilateur.
// Renvoie NULL après avoir affiché un message.
static LLVMTargetMachineRef create_machine(bool release) {
    LLVMInitializeNativeTarget();
    LLVMInitializeNativeAsmPrinter();

    char *triple = LLVMGetDefaultTargetTriple();
    char *message = NULL;
    LLVMTargetRef target = NULL;
    LLVMTargetMachineRef machine = NULL;
    if (LLVMGetTargetFromTriple(triple, &target, &message)) {
        diagnostic_report_tool(DIAG_INTERNAL, message);
        LLVMDisposeMessage(message);
    } else {
        // "generic" : l'exécutable marche aussi sur un processeur plus ancien.
        // PIC est exigé par le format d'exécutable par défaut sous Linux.
        machine = LLVMCreateTargetMachine(target, triple, "generic", "",
                                          release ? LLVMCodeGenLevelAggressive
                                                  : LLVMCodeGenLevelLess,
                                          LLVMRelocPIC,
                                          LLVMCodeModelDefault);
    }
    LLVMDisposeMessage(triple);
    return machine;
}

// O1 enlève le plus gros du code inutile tout en compilant vite. O3 cherche tout ce qui peut
// accélérer le programme.
static bool optimize(Codegen *codegen, LLVMTargetMachineRef machine, bool release) {
    LLVMPassBuilderOptionsRef options = LLVMCreatePassBuilderOptions();
    LLVMErrorRef error = LLVMRunPasses(codegen->module, release ? "default<O3>" : "default<O1>",
                                       machine, options);
    LLVMDisposePassBuilderOptions(options);

    if (error != LLVMErrorSuccess) {
        char *message = LLVMGetErrorMessage(error);
        diagnostic_report_tool(DIAG_INTERNAL, message);
        LLVMDisposeErrorMessage(message);
        return false;
    }
    return true;
}

static bool write_object(Codegen *codegen, LLVMTargetMachineRef machine,
                         const char *object_path) {
    char *message = NULL;
    if (LLVMTargetMachineEmitToFile(machine, codegen->module, object_path,
                                    LLVMObjectFile, &message)) {
        diagnostic_report_tool(DIAG_CANNOT_WRITE_FILE, message);
        LLVMDisposeMessage(message);
        return false;
    }
    return true;
}

bool codegen_write_object(Program *program, const char *object_path, bool release) {
    Codegen codegen = {.checks_contracts = !release};
    if (!generate_module(&codegen, program)) {
        return false;
    }

    bool success = false;
    LLVMTargetMachineRef machine = create_machine(release);
    if (machine != NULL) {
        // L'optimiseur a besoin des tailles et alignements de cette machine.
        LLVMTargetDataRef layout = LLVMCreateTargetDataLayout(machine);
        LLVMSetModuleDataLayout(codegen.module, layout);
        LLVMDisposeTargetData(layout);
        char *triple = LLVMGetTargetMachineTriple(machine);
        LLVMSetTarget(codegen.module, triple);
        LLVMDisposeMessage(triple);

        success = optimize(&codegen, machine, release) &&
                  write_object(&codegen, machine, object_path);
        LLVMDisposeTargetMachine(machine);
    }
    dispose_codegen(&codegen);
    return success;
}
