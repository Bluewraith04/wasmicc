#ifndef WASMICC_CPP_AST_H
#define WASMICC_CPP_AST_H

#include "cpp_type.h"
#include "source/source.h"

#include <stddef.h>
#include <stdint.h>

typedef struct wasmicc_cpp_expr wasmicc_cpp_expr;
typedef struct wasmicc_cpp_stmt wasmicc_cpp_stmt;
typedef struct wasmicc_cpp_decl wasmicc_cpp_decl;

typedef enum wasmicc_cpp_sym_kind {
    WASMICC_CPPSYM_LOCAL = 0,
    WASMICC_CPPSYM_PARAM,
    WASMICC_CPPSYM_GLOBAL,
    WASMICC_CPPSYM_FUNC,
    WASMICC_CPPSYM_TYPEDEF,
    WASMICC_CPPSYM_ENUM_CONST
} wasmicc_cpp_sym_kind;

struct wasmicc_cpp_sym {
    wasmicc_cpp_sym_kind kind;
    const char *name;
    const char *mangled_name;
    const char *ns_prefix;
    const wasmicc_cpp_type *type;
    wasmicc_cpp_type *owner_class;
    int is_static;
    int is_extern;
    int is_extern_c;
    const char *import_module;
    const char *import_name;
    const char *export_name;
    int is_constexpr;
    int addr_taken;
    int64_t enum_val;
    wasmicc_span span;
};

typedef enum wasmicc_cpp_unop {
    WASMICC_CPPUNOP_NEG = 0,
    WASMICC_CPPUNOP_PLUS,
    WASMICC_CPPUNOP_BITNOT,
    WASMICC_CPPUNOP_LOGNOT,
    WASMICC_CPPUNOP_ADDR,
    WASMICC_CPPUNOP_DEREF,
    WASMICC_CPPUNOP_PRE_INC,
    WASMICC_CPPUNOP_PRE_DEC,
    WASMICC_CPPUNOP_POST_INC,
    WASMICC_CPPUNOP_POST_DEC
} wasmicc_cpp_unop;

typedef enum wasmicc_cpp_binop {
    WASMICC_CPPBIN_ADD = 0,
    WASMICC_CPPBIN_SUB,
    WASMICC_CPPBIN_MUL,
    WASMICC_CPPBIN_DIV,
    WASMICC_CPPBIN_MOD,
    WASMICC_CPPBIN_SHL,
    WASMICC_CPPBIN_SHR,
    WASMICC_CPPBIN_BITAND,
    WASMICC_CPPBIN_BITXOR,
    WASMICC_CPPBIN_BITOR,
    WASMICC_CPPBIN_LT,
    WASMICC_CPPBIN_LE,
    WASMICC_CPPBIN_GT,
    WASMICC_CPPBIN_GE,
    WASMICC_CPPBIN_EQ,
    WASMICC_CPPBIN_NE,
    WASMICC_CPPBIN_LOGAND,
    WASMICC_CPPBIN_LOGOR,
    WASMICC_CPPBIN_ASSIGN,
    WASMICC_CPPBIN_ADD_ASSIGN,
    WASMICC_CPPBIN_SUB_ASSIGN,
    WASMICC_CPPBIN_MUL_ASSIGN,
    WASMICC_CPPBIN_DIV_ASSIGN,
    WASMICC_CPPBIN_COMMA
} wasmicc_cpp_binop;

typedef enum wasmicc_cpp_expr_kind {
    WASMICC_CPPEXPR_INT_LIT = 0,
    WASMICC_CPPEXPR_FLOAT_LIT,
    WASMICC_CPPEXPR_STR_LIT,
    WASMICC_CPPEXPR_NULLPTR,
    WASMICC_CPPEXPR_IDENT,
    WASMICC_CPPEXPR_THIS,
    WASMICC_CPPEXPR_UNARY,
    WASMICC_CPPEXPR_BINARY,
    WASMICC_CPPEXPR_TERNARY,
    WASMICC_CPPEXPR_CAST,
    WASMICC_CPPEXPR_SIZEOF,
    WASMICC_CPPEXPR_MEMBER,
    WASMICC_CPPEXPR_INDEX,
    WASMICC_CPPEXPR_CALL,
    WASMICC_CPPEXPR_METHOD_CALL,
    WASMICC_CPPEXPR_CONSTRUCT,
    WASMICC_CPPEXPR_NEW,
    WASMICC_CPPEXPR_DELETE,
    WASMICC_CPPEXPR_INIT_LIST,
    WASMICC_CPPEXPR_TRAP
} wasmicc_cpp_expr_kind;

struct wasmicc_cpp_expr {
    wasmicc_cpp_expr_kind kind;
    const wasmicc_cpp_type *type;
    wasmicc_span span;
    union {
        struct { int64_t val; } int_lit;
        struct { double val; } float_lit;
        struct { const uint8_t *bytes; size_t len; } str_lit;
        struct { wasmicc_cpp_sym *sym; } ident;
        struct { wasmicc_cpp_unop op; wasmicc_cpp_expr *operand; } unary;
        struct { wasmicc_cpp_binop op; wasmicc_cpp_expr *lhs; wasmicc_cpp_expr *rhs; } binary;
        struct { wasmicc_cpp_expr *cond; wasmicc_cpp_expr *then_e; wasmicc_cpp_expr *else_e; } ternary;
        struct { const wasmicc_cpp_type *target_type; wasmicc_cpp_expr *expr; } cast;
        struct { uint32_t size_val; } sizeof_expr;
        struct {
            wasmicc_cpp_expr *base;
            const wasmicc_cpp_field *field;
            const wasmicc_cpp_type *owner_class;
            int is_arrow;
        } member;
        struct { wasmicc_cpp_expr *base; wasmicc_cpp_expr *index; } index_op;
        struct {
            wasmicc_cpp_expr *callee;
            wasmicc_cpp_sym *resolved_sym;
            wasmicc_cpp_expr **args;
            size_t arg_count;
        } call;
        struct {
            wasmicc_cpp_expr *obj;
            int is_arrow;
            wasmicc_cpp_method *method;
            int32_t vtable_slot;
            int is_virtual_dispatch;
            wasmicc_cpp_expr **args;
            size_t arg_count;
        } method_call;
        struct {
            const wasmicc_cpp_type *cls_type;
            wasmicc_cpp_method *ctor;
            wasmicc_cpp_expr **args;
            size_t arg_count;
        } construct;
        struct {
            const wasmicc_cpp_type *alloc_type;
            wasmicc_cpp_method *ctor;
            wasmicc_cpp_expr **args;
            size_t arg_count;
        } new_expr;
        struct {
            wasmicc_cpp_expr *ptr;
            const wasmicc_cpp_type *elem_type;
        } del_expr;
        struct {
            wasmicc_cpp_expr **items;
            size_t item_count;
        } init_list;
    } as;
};

typedef enum wasmicc_cpp_stmt_kind {
    WASMICC_CPPSTMT_EMPTY = 0,
    WASMICC_CPPSTMT_BLOCK,
    WASMICC_CPPSTMT_VAR_DECL,
    WASMICC_CPPSTMT_EXPR,
    WASMICC_CPPSTMT_IF,
    WASMICC_CPPSTMT_WHILE,
    WASMICC_CPPSTMT_DO_WHILE,
    WASMICC_CPPSTMT_FOR,
    WASMICC_CPPSTMT_SWITCH,
    WASMICC_CPPSTMT_CASE,
    WASMICC_CPPSTMT_BREAK,
    WASMICC_CPPSTMT_CONTINUE,
    WASMICC_CPPSTMT_GOTO,
    WASMICC_CPPSTMT_LABEL,
    WASMICC_CPPSTMT_RETURN
} wasmicc_cpp_stmt_kind;

struct wasmicc_cpp_stmt {
    wasmicc_cpp_stmt_kind kind;
    wasmicc_span span;
    union {
        struct { wasmicc_cpp_stmt **stmts; size_t count; } block;
        struct {
            wasmicc_cpp_sym *sym;
            wasmicc_cpp_expr *init;
            wasmicc_cpp_method *ctor;
            wasmicc_cpp_expr **ctor_args;
            size_t ctor_arg_count;
        } var_decl;
        struct { wasmicc_cpp_expr *expr; } expr_stmt;
        struct { wasmicc_cpp_expr *cond; wasmicc_cpp_stmt *then_b; wasmicc_cpp_stmt *else_b; } if_stmt;
        struct { wasmicc_cpp_expr *cond; wasmicc_cpp_stmt *body; } while_stmt;
        struct { wasmicc_cpp_stmt *init; wasmicc_cpp_expr *cond; wasmicc_cpp_expr *post; wasmicc_cpp_stmt *body; } for_stmt;
        struct { wasmicc_cpp_expr *cond; wasmicc_cpp_stmt *body; } switch_stmt;
        struct { int64_t val; int is_default; wasmicc_cpp_stmt *stmt; } case_stmt;
        struct { const char *label; } goto_stmt;
        struct { const char *name; wasmicc_cpp_stmt *stmt; } label_stmt;
        struct { wasmicc_cpp_expr *expr; } ret_stmt;
    } as;
};

typedef struct wasmicc_cpp_mem_init {
    const wasmicc_cpp_field *field;
    wasmicc_cpp_type *base_class;
    wasmicc_cpp_method *base_ctor;
    wasmicc_cpp_expr **args;
    size_t arg_count;
} wasmicc_cpp_mem_init;

typedef enum wasmicc_cpp_decl_kind {
    WASMICC_CPPDECL_FUNC = 0,
    WASMICC_CPPDECL_GLOBAL_VAR,
    WASMICC_CPPDECL_CLASS
} wasmicc_cpp_decl_kind;

struct wasmicc_cpp_decl {
    wasmicc_cpp_decl_kind kind;
    wasmicc_cpp_sym *sym;
    wasmicc_cpp_type *cls_type;
    wasmicc_cpp_method *method_desc;
    wasmicc_cpp_sym **params;
    size_t param_count;
    wasmicc_cpp_mem_init *mem_inits;
    size_t mem_init_count;
    wasmicc_cpp_stmt *body;
    wasmicc_cpp_expr *init;
    const char *export_name;
    const char *import_module;
    const char *import_name;
    wasmicc_span span;
};

typedef struct wasmicc_cpp_tu {
    wasmicc_arena *arena;
    wasmicc_cpp_decl **decls;
    size_t decl_count;
    wasmicc_cpp_type **classes;
    size_t class_count;
} wasmicc_cpp_tu;

#endif /* WASMICC_CPP_AST_H */
