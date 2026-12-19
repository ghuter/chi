#include <assert.h>
#include <ctype.h>
#include <inttypes.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>

#include "lib/fatarena.h"
#include "lib/token.h"
#include "parser.h"
#include "analyzer.h"
#include "gen.h"

#define CODEADD(...) do { size_t sz = sprintf(hd, __VA_ARGS__); hd += sz; } while(0)
#define PTRNIL -1
#define TODO(message) \
    do { \
        fprintf(stderr, "TODO(%d): %s\n", __LINE__, message); \
    } while (0)

#define ERR(...) \
	do { \
	fprintf(stderr, "ERR(%d,%d): ", __LINE__, line); \
	fprintf(stderr, __VA_ARGS__); \
	fprintf(stderr, "\n"); \
	} while (0)

extern int ident2langtype[NLANGTYPE * 4];
extern int langtype2ident[NLANGTYPE];
extern int typeoffset;
extern int typeend;

extern FatArena ftast;
extern FatArena ftident;
extern FatArena ftimmed;
extern FatArena ftlit;
extern FatArena ftsym;
extern FatArena fttmp;

extern Symbols typesym;

char *hd = 0;

#define MAXCONSTINIT 512

typedef struct {
	intptr ident;
	const char *text;
} ConstInit;

static ConstInit g_constinit[MAXCONSTINIT];
static int g_nconstinit = 0;
static Bool g_has_dynamic_globals = 0;
static Bool g_nosubst = 0;

static const char *optype2inst[OP_NUM][NLANGTYPE] = {
	[OP_MUL] = {
		[U8]   = "mulu8",
		[U16]  = "mulu16",
		[U32]  = "mulu32",
		[U64]  = "mulu64",
		[U128] = "mulu128",
		[I8]   = "muli8",
		[I16]  = "muli16",
		[I32]  = "muli32",
		[I64]  = "muli64",
		[I128] = "muli128",
		[F32]  = "mulf32",
		[F64]  = "mulf64",
	},
	[OP_DIV] = {
		[U8]   = "quou8",
		[U16]  = "quou16",
		[U32]  = "quou32",
		[U64]  = "quou64",
		[U128] = "quou128",
		[I8]   = "quoi8",
		[I16]  = "quoi16",
		[I32]  = "quoi32",
		[I64]  = "quoi64",
		[I128] = "quoi128",
		[F32]  = "divf32",
		[F64]  = "divf64",
	},
	[OP_MOD] = {
		[U8]   = "remu8",
		[U16]  = "remu16",
		[U32]  = "remu32",
		[U64]  = "remu64",
		[U128] = "remu128",
		[I8]   = "remi8",
		[I16]  = "remi16",
		[I32]  = "remi32",
		[I64]  = "remi64",
		[I128] = "remi128",
	},
	[OP_ADD] = {
		[U8]   = "addu8",
		[U16]  = "addu16",
		[U32]  = "addu32",
		[U64]  = "addu64",
		[U128] = "addu128",
		[I8]   = "addi8",
		[I16]  = "addi16",
		[I32]  = "addi32",
		[I64]  = "addi64",
		[I128] = "addi128",
		[F32]  = "addf32",
		[F64]  = "addf64",
	},
	[OP_SUB] = {
		[U8]   = "subu8",
		[U16]  = "subu16",
		[U32]  = "subu32",
		[U64]  = "subu64",
		[U128] = "subu128",
		[I8]   = "subi8",
		[I16]  = "subi16",
		[I32]  = "subi32",
		[I64]  = "subi64",
		[I128] = "subi128",
		[F32]  = "subf32",
		[F64]  = "subf64",
	},
	[OP_LSHIFT] = {
		[U8]   = "shlu8",
		[U16]  = "shlu16",
		[U32]  = "shlu32",
		[U64]  = "shlu64",
		[U128] = "shlu128",
		[I8]   = "shli8",
		[I16]  = "shli16",
		[I32]  = "shli32",
		[I64]  = "shli64",
		[I128] = "shli128",
	},
	[OP_RSHIFT] = {
		[U8]   = "shru8",
		[U16]  = "shru16",
		[U32]  = "shru32",
		[U64]  = "shru64",
		[U128] = "shru128",
		[I8]   = "shri8",
		[I16]  = "shri16",
		[I32]  = "shri32",
		[I64]  = "shri64",
		[I128] = "shri128",
	},
	[OP_LT] = {
		[U8]   = "ltu8",
		[U16]  = "ltu16",
		[U32]  = "ltu32",
		[U64]  = "ltu64",
		[U128] = "ltu128",
		[I8]   = "lti8",
		[I16]  = "lti16",
		[I32]  = "lti32",
		[I64]  = "lti64",
		[I128] = "lti128",
		[F32]  = "ltf32",
		[F64]  = "ltf64",
	},
	[OP_GT] = {
		[U8]   = "gtu8",
		[U16]  = "gtu16",
		[U32]  = "gtu32",
		[U64]  = "gtu64",
		[U128] = "gtu128",
		[I8]   = "gti8",
		[I16]  = "gti16",
		[I32]  = "gti32",
		[I64]  = "gti64",
		[I128] = "gti128",
		[F32]  = "gtf32",
		[F64]  = "gtf64",
	},
	[OP_LE] = {
		[U8]   = "ltequ8",
		[U16]  = "ltequ16",
		[U32]  = "ltequ32",
		[U64]  = "ltequ64",
		[U128] = "ltequ128",
		[I8]   = "lteqi8",
		[I16]  = "lteqi16",
		[I32]  = "lteqi32",
		[I64]  = "lteqi64",
		[I128] = "lteqi128",
		[F32]  = "lteqf32",
		[F64]  = "lteqf64",
	},
	[OP_GE] = {
		[U8]   = "gtequ8",
		[U16]  = "gtequ16",
		[U32]  = "gtequ32",
		[U64]  = "gtequ64",
		[U128] = "gtequ128",
		[I8]   = "gteqi8",
		[I16]  = "gteqi16",
		[I32]  = "gteqi32",
		[I64]  = "gteqi64",
		[I128] = "gteqi128",
		[F32]  = "gteqf32",
		[F64]  = "gteqf64",
	},
	[OP_EQUAL] = {
		[U8]   = "equ8",
		[U16]  = "equ16",
		[U32]  = "equ32",
		[U64]  = "equ64",
		[U128] = "equ128",
		[I8]   = "eqi8",
		[I16]  = "eqi16",
		[I32]  = "eqi32",
		[I64]  = "eqi64",
		[I128] = "eqi128",
		[F32]  = "eqf32",
		[F64]  = "eqf64",
	},
	[OP_NEQUAL] = {
		[U8]   = "nequ8",
		[U16]  = "nequ16",
		[U32]  = "nequ32",
		[U64]  = "nequ64",
		[U128] = "nequ128",
		[I8]   = "neqi8",
		[I16]  = "neqi16",
		[I32]  = "neqi32",
		[I64]  = "neqi64",
		[I128] = "neqi128",
		[F32]  = "neqf32",
		[F64]  = "neqf64",
	},
	[OP_BAND] = {
		[U8]   = "andu8",
		[U16]  = "andu16",
		[U32]  = "andu32",
		[U64]  = "andu64",
		[U128] = "andu128",
		[I8]   = "andi8",
		[I16]  = "andi16",
		[I32]  = "andi32",
		[I64]  = "andi64",
		[I128] = "andi128",
	},
	[OP_BXOR] = {
		[U8]   = "xoru8",
		[U16]  = "xoru16",
		[U32]  = "xoru32",
		[U64]  = "xoru64",
		[U128] = "xoru128",
		[I8]   = "xori8",
		[I16]  = "xori16",
		[I32]  = "xori32",
		[I64]  = "xori64",
		[I128] = "xori128",
	},
	[OP_BOR] = {
		[U8]   = "oru8",
		[U16]  = "oru16",
		[U32]  = "oru32",
		[U64]  = "oru64",
		[U128] = "oru128",
		[I8]   = "ori8",
		[I16]  = "ori16",
		[I32]  = "ori32",
		[I64]  = "ori64",
		[I128] = "ori128",
	},
	[OP_LAND] = {
		[U8]   = "&&",
		[U16]  = "&&",
		[U32]  = "&&",
		[U64]  = "&&",
		[U128] = "&&",
		[I8]   = "&&",
		[I16]  = "&&",
		[I32]  = "&&",
		[I64]  = "&&",
		[I128] = "&&",
		[F32]  = "&&",
		[F64]  = "&&",
	},
	[OP_LOR] = {
		[U8]   = "||",
		[U16]  = "||",
		[U32]  = "||",
		[U64]  = "||",
		[U128] = "||",
		[I8]   = "||",
		[I16]  = "||",
		[I32]  = "||",
		[I64]  = "||",
		[I128] = "||",
		[F32]  = "||",
		[F64]  = "||",
	},
	[OP_BNOT] = {
		[U8]   = "!",
		[U16]  = "!",
		[U32]  = "!",
		[U64]  = "!",
		[U128] = "!",
		[I8]   = "!",
		[I16]  = "!",
		[I32]  = "!",
		[I64]  = "!",
		[I128] = "!",
		[F32]  = "!",
		[F64]  = "!",
	},
	[OP_LNOT] = {
		[U8]   = "!",
		[U16]  = "!",
		[U32]  = "!",
		[U64]  = "!",
		[U128] = "!",
		[I8]   = "!",
		[I16]  = "!",
		[I32]  = "!",
		[I64]  = "!",
		[I128] = "!",
		[F32]  = "!",
		[F64]  = "!",
	},
};

static const char* uop2str[UOP_NUM] = {
	[UOP_SUB]    = "-",
	[UOP_LNOT]   = "!",
	[UOP_BNOT]   = "~",
	[UOP_AT]     = "&",
	[UOP_DEREF]  = "*",
	[UOP_SIZEOF] = "sizeof",
};

// -------------------- Generation context

typedef struct {
	SModSign *sign;
	SModImpl *impl;
	SModSkel *skel;
	const char *prefix;
	Bool inmod;
} GenCtx;

static Symbols *g_mods = NULL;
static Symbols *g_typesym = NULL;

static void genexpr(intptr expr, GenCtx *ctx, Bool constinit);
static void genstmt(intptr stmt, GenCtx *ctx, Bool constinit);
static void gentype(intptr type, int ptrlvl, GenCtx *ctx);
static void genfunprot(StmtArray *pubsym, intptr stmt);
static void genfunbody(StmtArray *pubsym, intptr stmt, const char *prefix, SModSign *sign, GenCtx *ctx, Bool ismodule);
static void genmodfunprot(intptr stmt, const char *prefix, SModSign *sign, GenCtx *ctx);
static void genstructdef(SStruct *st, const char *prefix, GenCtx *ctx);
static void genmod(StmtArray *pubsym);

static const char *identstr(intptr ident)
{
	return (const char*) ftptr(&ftident, ident);
}

static int
langtypeof(intptr type)
{
	if (type == PTRNIL || type < typeoffset || type > typeend) {
		return -1;
	}
	return ident2langtype[type - typeoffset];
}

static Bool
isgenericident(intptr type)
{
	if (type == PTRNIL) {
		return 0;
	}
	const char *str = identstr(type);
	return isupper((unsigned char)str[0]) && str[1] == '\0';
}

static SModSign*
find_modsign(intptr ident)
{
	Symbol *sym = searchtopdcl(&g_mods[MODSIGN], ident);
	if (sym == NULL) {
		return NULL;
	}
	SModSign *sign = (SModSign*) ftptr(&ftast, sym->stmt);
	if (sign->kind != SMODSIGN) {
		return NULL;
	}
	return sign;
}

static SModSign*
find_modulesign(intptr modname)
{
	Symbol *sym = searchtopdcl(&g_mods[MODIMPL], modname);
	if (sym != NULL) {
		SModImpl *impl = (SModImpl*) ftptr(&ftast, sym->stmt);
		return find_modsign(impl->signature);
	}

	sym = searchtopdcl(&g_mods[MODDEF], modname);
	if (sym != NULL) {
		SModDef *def = (SModDef*) ftptr(&ftast, sym->stmt);
		Symbol *skel = searchtopdcl(&g_mods[MODSKEL], def->skeleton);
		if (skel == NULL) {
			return NULL;
		}
		SModSkel *sk = (SModSkel*) ftptr(&ftast, skel->stmt);
		return find_modsign(sk->signature);
	}

	return NULL;
}

static Bool
sighasmodules(SModSign *sign)
{
	return sign != NULL && sign->signatures != PTRNIL;
}

static SStruct*
find_sigstruct(SModSign *sign, intptr ident)
{
	if (sign == NULL) {
		return NULL;
	}
	intptr *stmts = (intptr*) ftptr(&ftast, sign->stmts);
	for (int i = 0; i < sign->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SSTRUCT) {
			continue;
		}
		SStruct *st = (SStruct*) u;
		if (st->ident == ident) {
			return st;
		}
	}
	return NULL;
}

static SModSign*
struct_owner(intptr type, GenCtx *ctx)
{
	// Global structs are not prefixed.
	if (g_typesym != NULL && searchtopdcl(g_typesym, type) != NULL) {
		return NULL;
	}
	if (ctx != NULL && ctx->sign != NULL && find_sigstruct(ctx->sign, type) != NULL) {
		return ctx->sign;
	}
	// Fallback for types flowing out of a module into top-level code.
	Symbol *syms = (Symbol*) ftptr(&ftsym, g_mods[MODSIGN].array);
	for (int i = 0; i < g_mods[MODSIGN].nsym; i++) {
		SModSign *sign = (SModSign*) ftptr(&ftast, syms[i].stmt);
		if (find_sigstruct(sign, type) != NULL) {
			return sign;
		}
	}
	return NULL;
}

static SSignature*
find_modparam(SModSign *sign, intptr ident)
{
	if (!sighasmodules(sign)) {
		return NULL;
	}
	SSignatures *sigs = (SSignatures*) ftptr(&ftast, sign->signatures);
	SSignature *s = (SSignature*) ftptr(&ftast, sigs->signs);
	for (int i = 0; i < sigs->nsign; i++) {
		if (s[i].ident == ident) {
			return s + i;
		}
	}
	return NULL;
}

static void
gentype(intptr type, int ptrlvl, GenCtx *ctx)
{
	if (type == PTRNIL) {
		CODEADD("void");
	} else if (isgenericident(type)) {
		CODEADD("void");
	} else {
		SModSign *owner = struct_owner(type, ctx);
		if (owner != NULL) {
			CODEADD("%s__%s", identstr(owner->ident), identstr(type));
		} else {
			CODEADD("%s", identstr(type));
		}
	}
	while (ptrlvl-- > 0) {
		CODEADD("*");
	}
}

static void
genstructname(intptr ident, GenCtx *ctx)
{
	SModSign *owner = struct_owner(ident, ctx);
	if (owner != NULL) {
		CODEADD("%s__%s", identstr(owner->ident), identstr(ident));
	} else {
		CODEADD("%s", identstr(ident));
	}
}

static void
genargs(intptr params, int nparam, GenCtx *ctx, Bool constinit)
{
	intptr *p = (intptr*) ftptr(&ftast, params);
	for (int i = 0; i < nparam; i++) {
		if (i != 0) {
			CODEADD(", ");
		}
		genexpr(p[i], ctx, constinit);
	}
}

static void
genptr_operand(intptr expr, GenCtx *ctx, Bool constinit)
{
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	if (*e == EACCESS) {
		EAccess *ac = (EAccess*) e;
		if (ac->ptrlvl > 0 && ac->type != PTRNIL) {
			CODEADD("((");
			gentype(ac->type, ac->ptrlvl, ctx);
			CODEADD(")(");
			genexpr(expr, ctx, constinit);
			CODEADD("))");
			return;
		}
	}
	genexpr(expr, ctx, constinit);
}

static const char *cops[OP_NUM] = {
	[OP_MUL]    = "*",
	[OP_DIV]    = "/",
	[OP_MOD]    = "%",
	[OP_ADD]    = "+",
	[OP_SUB]    = "-",
	[OP_LSHIFT] = "<<",
	[OP_RSHIFT] = ">>",
	[OP_LT]     = "<",
	[OP_GT]     = ">",
	[OP_LE]     = "<=",
	[OP_GE]     = ">=",
	[OP_EQUAL]  = "==",
	[OP_NEQUAL] = "!=",
	[OP_BAND]   = "&",
	[OP_BXOR]   = "^",
	[OP_BOR]    = "|",
	[OP_LAND]   = "&&",
	[OP_LOR]    = "||",
	[OP_BNOT]   = "~",
	[OP_LNOT]   = "!",
};

static void
genmodcall(intptr modname, intptr fnname, intptr params, int nparam, GenCtx *ctx, Bool constinit)
{
	SSignature *mp = ctx != NULL ? find_modparam(ctx->sign, modname) : NULL;
	if (mp != NULL) {
		SModSign *psign = find_modsign(mp->signature);
		CODEADD("__M->%s->%s(", identstr(modname), identstr(fnname));
		if (sighasmodules(psign)) {
			CODEADD("__M->%s_Modules", identstr(modname));
			if (nparam > 0) {
				CODEADD(", ");
			}
		}
		genargs(params, nparam, ctx, constinit);
		CODEADD(")");
		return;
	}

	SModSign *msign = find_modulesign(modname);
	CODEADD("%s.%s(", identstr(modname), identstr(fnname));
	if (sighasmodules(msign)) {
		CODEADD("&%s_Modules", identstr(modname));
		if (nparam > 0) {
			CODEADD(", ");
		}
	}
	genargs(params, nparam, ctx, constinit);
	CODEADD(")");
}

static SSign*
own_signature_fun(GenCtx *ctx, intptr ident)
{
	if (ctx == NULL || ctx->sign == NULL || ctx->prefix == NULL) {
		return NULL;
	}
	intptr *stmts = (intptr*) ftptr(&ftast, ctx->sign->stmts);
	for (int i = 0; i < ctx->sign->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SSIGN) {
			continue;
		}
		SSign *fun = (SSign*) u;
		if (fun->ident == ident) {
			return fun;
		}
	}
	return NULL;
}

static void
genowncall(GenCtx *ctx, intptr fnname, intptr params, int nparam, Bool constinit)
{
	CODEADD("%s__%s(", ctx->prefix, identstr(fnname));
	Bool first = 1;
	if (sighasmodules(ctx->sign)) {
		CODEADD("__M");
		first = 0;
	}
	if (nparam > 0) {
		if (!first) {
			CODEADD(", ");
		}
		genargs(params, nparam, ctx, constinit);
	}
	CODEADD(")");
}

static const char*
lookupconstinit(intptr ident)
{
	for (int i = g_nconstinit - 1; i >= 0; i--) {
		if (g_constinit[i].ident == ident) {
			return g_constinit[i].text;
		}
	}
	return NULL;
}

static void
genexpr(intptr expr, GenCtx *ctx, Bool constinit)
{
	UnknownExpr *ptr = (UnknownExpr*) ftptr(&ftast, expr);

	switch (*ptr) {
	case ENONE:
		break;
	case ECSTI: {
		Csti *csti = (Csti*) ptr;
		CODEADD("%"PRId64, *((int64_t*) ftptr(&ftimmed, csti->addr)));
		break;
	}
	case ECSTF: {
		Cstf *cstf = (Cstf*) ptr;
		CODEADD("%f", *((double*) ftptr(&ftimmed, cstf->addr)));
		break;
	}
	case ECSTS: {
		Csts *csts = (Csts*) ptr;
		CODEADD("((u8*)\"%s\")", (char*) ftptr(&ftlit, csts->addr));
		break;
	}
	case ETRUE:
		CODEADD("1");
		break;
	case EFALSE:
		CODEADD("0");
		break;
	case EMEM: {
		Mem *mem = (Mem*) ptr;
		if (constinit && !g_nosubst) {
			const char *text = lookupconstinit(mem->addr);
			if (text != NULL) {
				CODEADD("(%s)", text);
				break;
			}
		}
		CODEADD("%s", identstr(mem->addr));
		break;
	}
	case EBINOP: {
		EBinop *binop = (EBinop*) ptr;
		Op op = binop->op;
		int rtype = langtypeof(binop->type);
		int otype = langtypeof(binop->optype);
		Bool compare = (op >= OP_LT && op <= OP_NEQUAL);
		Bool logical = (op == OP_LAND || op == OP_LOR);
		Bool ptrarith = (!compare && !logical && binop->ptrlvl > 0);

		if (constinit) {
			if (compare || logical) {
				CODEADD("((bool)((");
				genptr_operand(binop->left, ctx, 1);
				CODEADD(") %s (", cops[op]);
				genptr_operand(binop->right, ctx, 1);
				CODEADD(")))");
			} else {
				CODEADD("((");
				gentype(binop->type, binop->ptrlvl, ctx);
				CODEADD(")((");
				genptr_operand(binop->left, ctx, 1);
				CODEADD(") %s (", cops[op]);
				genptr_operand(binop->right, ctx, 1);
				CODEADD(")))");
			}
			break;
		}

		if (ptrarith) {
			CODEADD("(");
			genptr_operand(binop->left, ctx, 0);
			CODEADD(" %s ", cops[op]);
			genptr_operand(binop->right, ctx, 0);
			CODEADD(")");
			break;
		}

		if (logical || compare) {
			if (binop->optrlvl > 0 || otype == BOOL) {
				CODEADD("(");
				genptr_operand(binop->left, ctx, 0);
				CODEADD(" %s ", cops[op]);
				genptr_operand(binop->right, ctx, 0);
				CODEADD(")");
				break;
			}
			if (otype < 0 || optype2inst[op][otype] == NULL) {
				ERR("Invalid type for binop <%s>.", opstrs[op]);
				break;
			}
			CODEADD("%s(", optype2inst[op][otype]);
			genexpr(binop->left, ctx, 0);
			CODEADD(", ");
			genexpr(binop->right, ctx, 0);
			CODEADD(")");
			break;
		}

		if (rtype < 0 || optype2inst[op][rtype] == NULL) {
			ERR("Invalid type for binop <%s>.", opstrs[op]);
			break;
		}
		CODEADD("%s(", optype2inst[op][rtype]);
		genexpr(binop->left, ctx, 0);
		CODEADD(", ");
		genexpr(binop->right, ctx, 0);
		CODEADD(")");
		break;
	}
	case EUNOP: {
		EUnop *unop = (EUnop*) ptr;
		switch (unop->op) {
		case UOP_AT: {
			Bool save = g_nosubst;
			g_nosubst = 1;
			CODEADD("&(");
			genexpr(unop->expr, ctx, constinit);
			CODEADD(")");
			g_nosubst = save;
			break;
		}
		case UOP_DEREF:
			CODEADD("*((");
			gentype(unop->type, unop->ptrlvl + 1, ctx);
			CODEADD(")(");
			genexpr(unop->expr, ctx, constinit);
			CODEADD("))");
			break;
		case UOP_SIZEOF:
			CODEADD("sizeof(");
			if (unop->istype) {
				gentype(unop->ttype, unop->tptrlvl, ctx);
			} else {
				genexpr(unop->expr, ctx, 0);
			}
			CODEADD(")");
			break;
		default:
			CODEADD("%s(", uop2str[unop->op]);
			genexpr(unop->expr, ctx, constinit);
			CODEADD(")");
			break;
		}
		break;
	}
	case ECALL: {
		ECall *call = (ECall*) ptr;
		UnknownExpr *callee = (UnknownExpr*) ftptr(&ftast, call->expr);
		if (*callee == EMEM) {
			Mem *mem = (Mem*) callee;
			if (own_signature_fun(ctx, mem->addr) != NULL) {
				genowncall(ctx, mem->addr, call->params, call->nparam, constinit);
				break;
			}
		}
		if (*callee == EACCESS) {
			EAccess *ac = (EAccess*) callee;
			UnknownExpr *base = (UnknownExpr*) ftptr(&ftast, ac->expr);
			if (*base == EMEM) {
				Mem *mem = (Mem*) base;
				genmodcall(mem->addr, ac->ident, call->params, call->nparam, ctx, constinit);
				break;
			}
		}
		genexpr(call->expr, ctx, constinit);
		CODEADD("(");
		genargs(call->params, call->nparam, ctx, constinit);
		CODEADD(")");
		break;
	}
	case EACCESS: {
		EAccess *ac = (EAccess*) ptr;
		if (ac->enumconst) {
			Mem *mem = (Mem*) ftptr(&ftast, ac->expr);
			CODEADD("%s__%s", identstr(mem->addr), identstr(ac->ident));
			break;
		}
		CODEADD("(");
		genexpr(ac->expr, ctx, constinit);
		CODEADD(").%s", identstr(ac->ident));
		break;
	}
	case ESUBSCR: {
		ESubscr *sb = (ESubscr*) ptr;
		CODEADD("((");
		gentype(sb->type, sb->ptrlvl + 1, ctx);
		CODEADD(")(");
		genexpr(sb->expr, ctx, constinit);
		CODEADD("))[");
		genexpr(sb->idxexpr, ctx, constinit);
		CODEADD("]");
		break;
	}
	case ESTRUCT: {
		EStruct *st = (EStruct*) ptr;
		CODEADD("(struct ");
		genstructname(st->ident, ctx);
		CODEADD(") { ");
		EElem *elem = (EElem*) ftptr(&ftast, st->elems);
		for (int i = 0; i < st->nelem; i++) {
			if (i != 0) {
				CODEADD(", ");
			}
			CODEADD(".%s = ", identstr(elem->ident));
			genexpr(elem->expr, ctx, constinit);
			elem++;
		}
		CODEADD(" }");
		break;
	}
	case ECAST: {
		ECast *c = (ECast*) ptr;
		CODEADD("((");
		gentype(c->type, c->ptrlvl, ctx);
		CODEADD(")(");
		genexpr(c->expr, ctx, constinit);
		CODEADD("))");
		break;
	}
	default:
		ERR("Unreachable expression: %s", exprstrs[*ptr]);
		break;
	}
}

static void
genstructdef(SStruct *st, const char *prefix, GenCtx *ctx)
{
	if (prefix != NULL) {
		CODEADD("struct %s__%s {\n", prefix, identstr(st->ident));
	} else {
		CODEADD("typedef struct %s %s;\n", identstr(st->ident), identstr(st->ident));
		CODEADD("struct %s {\n", identstr(st->ident));
	}

	SMember *members = (SMember*) ftptr(&ftast, st->members);
	for (int i = 0; i < st->nmember; i++) {
		CODEADD("\t");
		gentype(members[i].type, members[i].ptrlvl, ctx);
		CODEADD(" %s;\n", identstr(members[i].ident));
	}
	CODEADD("};\n");
}

static void
genstmt(intptr stmt, GenCtx *ctx, Bool constinit)
{
	UnknownStmt *ptr = (UnknownStmt*) ftptr(&ftast, stmt);
	if (stmt == PTRNIL) {
		return;
	}

	switch (*ptr) {
	case SNOP:
		break;
	case SSTRUCT: {
		genstructdef((SStruct*) ptr, NULL, ctx);
		break;
	}
	case SENUM: {
		SEnum *en = (SEnum*) ptr;
		const char *name = identstr(en->ident);
		CODEADD("typedef i32 %s;\n", name);
		CODEADD("enum {\n");
		SEnumMember *members = (SEnumMember*) ftptr(&ftast, en->members);
		for (int i = 0; i < en->nmember; i++) {
			CODEADD("\t%s__%s = %" PRId64 ",\n", name, identstr(members[i].ident), members[i].value);
		}
		CODEADD("};\n");
		break;
	}
	case SDECL: {
		SDecl *decl = (SDecl*) ptr;
		if (decl->type == PTRNIL) {
			ERR("Missing type information.");
			break;
		}
		gentype(decl->type, decl->ptrlvl, ctx);
		CODEADD(" %s = ", identstr(decl->ident));
		genexpr(decl->expr, ctx, constinit);
		CODEADD(";\n");
		break;
	}
	case SFUN: {
		static StmtArray nopub = {0};
		genfunbody(&nopub, stmt, NULL, NULL, ctx, 0);
		break;
	}
	case SRETURN: {
		SReturn *ret = (SReturn*) ptr;
		if (ret->expr == PTRNIL) {
			CODEADD("return;\n");
		} else {
			CODEADD("return ");
			genexpr(ret->expr, ctx, 0);
			CODEADD(";\n");
		}
		break;
	}
	case SASSIGN: {
		SAssign *assign = (SAssign*) ptr;
		CODEADD("%s = ", identstr(assign->ident));
		genexpr(assign->expr, ctx, 0);
		CODEADD(";\n");
		break;
	}
	case SEXPRASSIGN: {
		SExprAssign *assign = (SExprAssign*) ptr;
		genexpr(assign->left, ctx, 0);
		CODEADD(" = ");
		genexpr(assign->right, ctx, 0);
		CODEADD(";\n");
		break;
	}
	case SIF: {
		SIf *_if = (SIf*) ptr;
		CODEADD("if (");
		genexpr(_if->cond, ctx, 0);
		CODEADD(") {\n");
		genstmt(_if->ifstmt, ctx, 0);

		if (_if->elsestmt != PTRNIL) {
			CODEADD("} else {\n");
			genstmt(_if->elsestmt, ctx, 0);
		}
		CODEADD("}\n");
		break;
	}
	case SSEQ: {
		SSeq *seq = (SSeq*) ptr;
		genstmt(seq->stmt, ctx, 0);
		genstmt(seq->nxt, ctx, 0);
		break;
	}
	case SBLOCK: {
		SBlock *block = (SBlock*) ptr;
		CODEADD("{\n");
		genstmt(block->stmt, ctx, 0);
		CODEADD("}\n");
		break;
	}
	case SFOR: {
		SFor *_for = (SFor*) ptr;
		CODEADD("for (\n");
		char *start1 = hd;
		genstmt(_for->stmt1, ctx, 0);
		if (hd == start1) {
			CODEADD(";\n");
		}
		genexpr(_for->expr, ctx, 0);
		CODEADD(";\n");
		char *start2 = hd;
		genstmt(_for->stmt2, ctx, 0);
		if (hd - start2 >= 2 && hd[-2] == ';') {
			hd -= 2;
		}
		CODEADD("\n) {\n");
		genstmt(_for->forstmt, ctx, 0);
		CODEADD("}\n");
		break;
	}
	case SWHILE: {
		SWhile *w = (SWhile*) ptr;
		CODEADD("while (");
		genexpr(w->cond, ctx, 0);
		CODEADD(") {\n");
		genstmt(w->stmt, ctx, 0);
		CODEADD("}\n");
		break;
	}
	case SBREAK:
		CODEADD("break;\n");
		break;
	case SCONTINUE:
		CODEADD("continue;\n");
		break;
	case SEXPR: {
		SExpr *e = (SExpr*) ptr;
		genexpr(e->expr, ctx, 0);
		CODEADD(";\n");
		break;
	}
	case SCALL: {
		SCall *call = (SCall*) ptr;
		if (own_signature_fun(ctx, call->ident) != NULL) {
			genowncall(ctx, call->ident, call->params, call->nparam, 0);
			CODEADD(";\n");
			break;
		}
		CODEADD("%s(", identstr(call->ident));
		genargs(call->params, call->nparam, ctx, 0);
		CODEADD(");\n");
		break;
	}
	case SACCESSMOD: {
		SAccessMod *access = (SAccessMod*) ptr;
		SCall *call = (SCall*) ftptr(&ftast, access->stmt);
		genmodcall(access->mod, call->ident, call->params, call->nparam, ctx, 0);
		CODEADD(";\n");
		break;
	}
	case SSIGN: {
		SSign *sig = (SSign*) ptr;
		gentype(sig->type, sig->ptrlvl, ctx);
		CODEADD(" %s(", identstr(sig->ident));
		SMember *members = (SMember*) ftptr(&ftast, sig->params);
		for (int i = 0; i < sig->nparam; i++) {
			if (i != 0) {
				CODEADD(", ");
			}
			gentype(members[i].type, members[i].ptrlvl, ctx);
			CODEADD(" %s", identstr(members[i].ident));
		}
		CODEADD(");\n");
		break;
	}
	case SIMPORT:
		// Imports are not implemented yet.
		break;
	default:
		ERR("Unreachable statement in genstmt: %s", stmtstrs[*ptr]);
		break;
	}
}

static void
genfunprot(StmtArray *pubsym, intptr stmt)
{
	UnknownStmt *ptr = (UnknownStmt*) ftptr(&ftast, stmt);
	if (stmt == PTRNIL || (*ptr != SFUN && *ptr != SSIGN)) {
		return;
	}

	SFun *fun = (SFun*) ptr;
	static const EStmt funkind[] = { SFUN, SNOP };
	const char *fun_ident = identstr(fun->ident);
	Bool ismain = (strcmp(fun_ident, "main") == 0);

	// Prototypes without a body are external declarations. Public and main
	// functions also have external linkage.
	if (*ptr == SFUN && !ispub(pubsym, fun->ident, funkind) && !ismain) {
		CODEADD("static ");
	}

	gentype(fun->type, fun->ptrlvl, NULL);
	CODEADD("\n%s(", fun_ident);

	if (fun->nparam == 0) {
		CODEADD("void");
	} else {
		SMember *members = (SMember*) ftptr(&ftast, fun->params);
		for (int i = 0; i < fun->nparam; i++) {
			if (i != 0) {
				CODEADD(", ");
			}
			gentype(members[i].type, members[i].ptrlvl, NULL);
			CODEADD(" %s", identstr(members[i].ident));
		}
	}
	CODEADD(");\n");
}

static void
genfunbody(StmtArray *pubsym, intptr stmt, const char *prefix, SModSign *sign, GenCtx *ctx, Bool ismodule)
{
	UnknownStmt *ptr = (UnknownStmt*) ftptr(&ftast, stmt);
	if (stmt == PTRNIL || *ptr != SFUN) {
		return;
	}

	SFun *fun = (SFun*) ptr;
	const char *fun_ident = identstr(fun->ident);
	Bool ismain = (strcmp(fun_ident, "main") == 0);

	if (ismodule) {
		CODEADD("static ");
	} else {
		static const EStmt funkind[] = { SFUN, SNOP };
		if (!ismain && !ispub(pubsym, fun->ident, funkind)) {
			CODEADD("static ");
		}
	}

	gentype(fun->type, fun->ptrlvl, ctx);
	CODEADD("\n");
	if (prefix != NULL) {
		CODEADD("%s__", prefix);
	}
	CODEADD("%s(", fun_ident);

	Bool first = 1;
	if (ismodule && sighasmodules(sign)) {
		CODEADD("%s__Modules *__M", identstr(sign->ident));
		first = 0;
	}

	if (fun->nparam > 0) {
		SMember *members = (SMember*) ftptr(&ftast, fun->params);
		for (int i = 0; i < fun->nparam; i++) {
			if (!first) {
				CODEADD(", ");
			}
			first = 0;
			gentype(members[i].type, members[i].ptrlvl, ctx);
			CODEADD(" %s", identstr(members[i].ident));
		}
	}
	if (first) {
		CODEADD("void");
	}
	CODEADD(")\n{\n");
	if (!ismodule && ismain && g_has_dynamic_globals) {
		CODEADD("chi_init();\n");
	}
	genstmt(fun->stmt, ctx, 0);
	CODEADD("}\n");
}

static void
genmodfunprot(intptr stmt, const char *prefix, SModSign *sign, GenCtx *ctx)
{
	UnknownStmt *ptr = (UnknownStmt*) ftptr(&ftast, stmt);
	if (stmt == PTRNIL || *ptr != SFUN) {
		return;
	}
	SFun *fun = (SFun*) ptr;

	CODEADD("static ");
	gentype(fun->type, fun->ptrlvl, ctx);
	CODEADD("\n%s__%s(", prefix, identstr(fun->ident));

	Bool first = 1;
	if (sighasmodules(sign)) {
		CODEADD("%s__Modules *__M", identstr(sign->ident));
		first = 0;
	}
	if (fun->nparam > 0) {
		SMember *members = (SMember*) ftptr(&ftast, fun->params);
		for (int i = 0; i < fun->nparam; i++) {
			if (!first) {
				CODEADD(", ");
			}
			first = 0;
			gentype(members[i].type, members[i].ptrlvl, ctx);
			CODEADD(" %s", identstr(members[i].ident));
		}
	}
	if (first) {
		CODEADD("void");
	}
	CODEADD(");\n");
}

static void
genbundle(intptr modident, SModSign *sign, intptr modules)
{
	if (!sighasmodules(sign)) {
		return;
	}

	SSignatures *params = (SSignatures*) ftptr(&ftast, sign->signatures);
	SSignature *p = (SSignature*) ftptr(&ftast, params->signs);
	SSignature *m = NULL;
	if (modules != PTRNIL) {
		SSignatures *ms = (SSignatures*) ftptr(&ftast, modules);
		m = (SSignature*) ftptr(&ftast, ms->signs);
	}

	CODEADD("%s__Modules %s_Modules = {\n", identstr(sign->ident), identstr(modident));
	for (int i = 0; i < params->nsign; i++) {
		const char *pname = identstr(p[i].ident);
		const char *mname = (m != NULL && i < params->nsign) ? identstr(m[i].signature) : NULL;
		if (mname == NULL) {
			continue;
		}
		CODEADD("\t.%s = &%s,\n", pname, mname);

		SModSign *psign = find_modsign(p[i].signature);
		if (sighasmodules(psign)) {
			CODEADD("\t.%s_Modules = &%s_Modules,\n", pname, mname);
		}
	}
	CODEADD("};\n");
}

static void
genimpl(SModImpl *impl, SModSign *sign)
{
	if (impl->kind == SDECLMODIMPL) {
		return;
	}
	const char *impl_name = identstr(impl->ident);
	const char *sign_name = identstr(sign->ident);
	GenCtx ctx = { .sign = sign, .impl = impl, .skel = NULL, .prefix = impl_name, .inmod = sighasmodules(sign) };

	CODEADD("// implementation: %s\n", impl_name);
	intptr *stmts = (intptr*) ftptr(&ftast, impl->stmts);
	for (int i = 0; i < impl->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		genmodfunprot(stmts[i], impl_name, sign, &ctx);
	}
	if (impl->nstmt > 0) {
		CODEADD("\n");
	}
	for (int i = 0; i < impl->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		genfunbody(NULL, stmts[i], impl_name, sign, &ctx, 1);
	}
	CODEADD("\n");

	Bool hasgen = (sign->generics != PTRNIL);
	CODEADD("%s %s = (%s) {\n", sign_name, impl_name, sign_name);
	for (int i = 0; i < impl->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		SFun *fun = (SFun*) u;
		const char *fn = identstr(fun->ident);
		if (hasgen) {
			CODEADD("\t.%s = (%s_fn)%s__%s,\n", fn, fn, impl_name, fn);
		} else {
			CODEADD("\t.%s = %s__%s,\n", fn, impl_name, fn);
		}
	}
	CODEADD("};\n");
	genbundle(impl->ident, sign, impl->modules);
	CODEADD("\n");
}

static void
genskel(SModSkel *skel, SModSign *sign)
{
	if (skel->kind == SDECLMODSKEL) {
		return;
	}
	const char *skel_name = identstr(skel->ident);
	GenCtx ctx = { .sign = sign, .impl = NULL, .skel = skel, .prefix = skel_name, .inmod = sighasmodules(sign) };

	CODEADD("// skeleton: %s\n", skel_name);
	intptr *stmts = (intptr*) ftptr(&ftast, skel->stmts);
	for (int i = 0; i < skel->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		genmodfunprot(stmts[i], skel_name, sign, &ctx);
	}
	if (skel->nstmt > 0) {
		CODEADD("\n");
	}
	for (int i = 0; i < skel->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		genfunbody(NULL, stmts[i], skel_name, sign, &ctx, 1);
	}
	CODEADD("\n");
}

static void
gendef(SModDef *def, SModSkel *skel, SModSign *sign)
{
	const char *def_name = identstr(def->ident);
	const char *skel_name = identstr(skel->ident);
	const char *sign_name = identstr(sign->ident);

	CODEADD("// definition: %s\n", def_name);
	CODEADD("%s %s = (%s) {\n", sign_name, def_name, sign_name);
	intptr *stmts = (intptr*) ftptr(&ftast, skel->stmts);
	for (int i = 0; i < skel->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[i]);
		if (*u != SFUN) {
			continue;
		}
		SFun *fun = (SFun*) u;
		const char *fn = identstr(fun->ident);
		CODEADD("\t.%s = %s__%s,\n", fn, skel_name, fn);
	}
	CODEADD("};\n");
	genbundle(def->ident, sign, def->modules);
	CODEADD("\n");
}

static void
genmod(StmtArray *pubsym)
{
	(void) pubsym;
	Symbols *sig = &g_mods[MODSIGN];

	CODEADD("// --- SIGNATURES\n");

	// Forward declarations.
	Symbol *sym = (Symbol*) ftptr(&ftsym, sig->array);
	for (int i = 0; i < sig->nsym; i++) {
		SModSign *s = (SModSign*) ftptr(&ftast, sym[i].stmt);
		const char *sn = identstr(s->ident);
		CODEADD("typedef struct %s %s;\n", sn, sn);
		if (sighasmodules(s)) {
			CODEADD("typedef struct %s__Modules %s__Modules;\n", sn, sn);
		}
		intptr *stmts = (intptr*) ftptr(&ftast, s->stmts);
		for (int j = 0; j < s->nstmt; j++) {
			UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[j]);
			if (*u != SSTRUCT) {
				continue;
			}
			SStruct *st = (SStruct*) u;
			CODEADD("typedef struct %s__%s %s__%s;\n", sn, identstr(st->ident), sn, identstr(st->ident));
		}
	}
	CODEADD("\n");

	for (int i = 0; i < sig->nsym; i++) {
		SModSign *s = (SModSign*) ftptr(&ftast, sym[i].stmt);
		const char *sn = identstr(s->ident);
		GenCtx ctx = { .sign = s, .impl = NULL, .skel = NULL, .inmod = sighasmodules(s) };
		intptr *stmts = (intptr*) ftptr(&ftast, s->stmts);

		CODEADD("// signature: %s\n", sn);

		CODEADD("// signature's data types first\n");
		for (int j = 0; j < s->nstmt; j++) {
			UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[j]);
			if (*u != SSTRUCT) {
				continue;
			}
			genstructdef((SStruct*) u, sn, &ctx);
		}
		CODEADD("\n");

		if (sighasmodules(s)) {
			CODEADD("// signature's modules\n");
			CODEADD("struct %s__Modules {\n", sn);
			SSignatures *params = (SSignatures*) ftptr(&ftast, s->signatures);
			SSignature *p = (SSignature*) ftptr(&ftast, params->signs);
			for (int j = 0; j < params->nsign; j++) {
				CODEADD("\t%s *%s;\n", identstr(p[j].signature), identstr(p[j].ident));
				SModSign *psign = find_modsign(p[j].signature);
				if (sighasmodules(psign)) {
					CODEADD("\t%s__Modules *%s_Modules;\n", identstr(p[j].signature), identstr(p[j].ident));
				}
			}
			CODEADD("};\n\n");
		}

		CODEADD("// signature's function pointers\n");
		for (int j = 0; j < s->nstmt; j++) {
			UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[j]);
			if (*u != SSIGN) {
				continue;
			}
			SFun *fun = (SFun*) u;
			const char *fn = identstr(fun->ident);
			Bool first = 1;

			CODEADD("typedef ");
			gentype(fun->type, fun->ptrlvl, &ctx);
			CODEADD(" (*%s_fn)(", fn);
			if (sighasmodules(s)) {
				CODEADD("%s__Modules *__M", sn);
				first = 0;
			}
			if (fun->nparam > 0) {
				SMember *members = (SMember*) ftptr(&ftast, fun->params);
				for (int k = 0; k < fun->nparam; k++) {
					if (!first) {
						CODEADD(", ");
					}
					first = 0;
					gentype(members[k].type, members[k].ptrlvl, &ctx);
					CODEADD(" %s", identstr(members[k].ident));
				}
			}
			if (first) {
				CODEADD("void");
			}
			CODEADD(");\n");
		}
		CODEADD("\n");

		CODEADD("// signature's vtable\n");
		CODEADD("struct %s {\n", sn);
		for (int j = 0; j < s->nstmt; j++) {
			UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmts[j]);
			if (*u != SSIGN) {
				continue;
			}
			SFun *fun = (SFun*) u;
			const char *fn = identstr(fun->ident);
			CODEADD("\t%s_fn %s;\n", fn, fn);
		}
		CODEADD("};\n\n");
	}

	CODEADD("// --- MODULE DECLARATIONS\n");
	Symbols *impls = &g_mods[MODIMPL];
	Symbol *implsym = (Symbol*) ftptr(&ftsym, impls->array);
	for (int i = 0; i < impls->nsym; i++) {
		SModImpl *impl = (SModImpl*) ftptr(&ftast, implsym[i].stmt);
		SModSign *sign = find_modsign(impl->signature);
		if (sign == NULL) {
			continue;
		}
		CODEADD("extern %s %s;\n", identstr(sign->ident), identstr(impl->ident));
		if (sighasmodules(sign)) {
			CODEADD("extern %s__Modules %s_Modules;\n", identstr(sign->ident), identstr(impl->ident));
		}
	}
	Symbols *defs = &g_mods[MODDEF];
	Symbol *defsym = (Symbol*) ftptr(&ftsym, defs->array);
	for (int i = 0; i < defs->nsym; i++) {
		SModDef *def = (SModDef*) ftptr(&ftast, defsym[i].stmt);
		SModSign *sign = find_modulesign(def->ident);
		if (sign == NULL) {
			continue;
		}
		CODEADD("extern %s %s;\n", identstr(sign->ident), identstr(def->ident));
		if (sighasmodules(sign)) {
			CODEADD("extern %s__Modules %s_Modules;\n", identstr(sign->ident), identstr(def->ident));
		}
	}
	CODEADD("\n");

	CODEADD("// --- IMPLEMENTATIONS\n");
	for (int i = 0; i < impls->nsym; i++) {
		SModImpl *impl = (SModImpl*) ftptr(&ftast, implsym[i].stmt);
		SModSign *sign = find_modsign(impl->signature);
		if (sign == NULL) {
			continue;
		}
		genimpl(impl, sign);
	}

	CODEADD("// --- SKELETONS\n");
	Symbols *skels = &g_mods[MODSKEL];
	Symbol *skelsym = (Symbol*) ftptr(&ftsym, skels->array);
	for (int i = 0; i < skels->nsym; i++) {
		SModSkel *skel = (SModSkel*) ftptr(&ftast, skelsym[i].stmt);
		SModSign *sign = find_modsign(skel->signature);
		if (sign == NULL) {
			continue;
		}
		genskel(skel, sign);
	}

	CODEADD("// --- DEFINITIONS\n");
	for (int i = 0; i < defs->nsym; i++) {
		SModDef *def = (SModDef*) ftptr(&ftast, defsym[i].stmt);
		Symbol *skelsym2 = searchtopdcl(&g_mods[MODSKEL], def->skeleton);
		if (skelsym2 == NULL) {
			continue;
		}
		SModSkel *skel = (SModSkel*) ftptr(&ftast, skelsym2->stmt);
		SModSign *sign = find_modsign(skel->signature);
		if (sign == NULL) {
			continue;
		}
		gendef(def, skel, sign);
	}
	CODEADD("\n");
}

static void
genGlobalDecl(SDecl *decl)
{
	if (decl->constinit) {
		gentype(decl->type, decl->ptrlvl, NULL);
		CODEADD(" %s = ", identstr(decl->ident));
		char *start = hd;
		genexpr(decl->expr, NULL, 1);
		char *end = hd;
		CODEADD(";\n");

		size_t len = (size_t)(end - start);
		if (g_nconstinit >= MAXCONSTINIT) {
			ERR("Too many constant globals.");
			return;
		}
		int idx = ftalloc(&fttmp, len + 1);
		if (idx < 0) {
			ERR("Out of memory while saving a constant global initializer.");
			return;
		}
		char *text = (char*) ftptr(&fttmp, idx);
		memcpy(text, start, len);
		text[len] = '\0';
		g_constinit[g_nconstinit].ident = decl->ident;
		g_constinit[g_nconstinit].text = text;
		g_nconstinit++;
		return;
	}

	// Non-constant globals are zero-initialized statically and assigned in
	// declaration order by the generated chi_init() before main.
	g_has_dynamic_globals = 1;
	gentype(decl->type, decl->ptrlvl, NULL);
	CODEADD(" %s;\n", identstr(decl->ident));
}

static void
genChiInits(Symbols identsym)
{
	if (!g_has_dynamic_globals) {
		return;
	}
	Symbol *symd = (Symbol*) ftptr(&ftsym, identsym.array);
	CODEADD("// --- RUNTIME GLOBAL INITIALIZERS\n");
	CODEADD("static void chi_init(void)\n{\n");
	for (int i = 0; i < identsym.nsym; i++) {
		SDecl *decl = (SDecl*) ftptr(&ftast, symd[i].stmt);
		if (decl->constinit) {
			continue;
		}
		CODEADD("%s = ", identstr(decl->ident));
		genexpr(decl->expr, NULL, 0);
		CODEADD(";\n");
	}
	CODEADD("}\n\n");
}

size_t
gen(char *code, Symbols typesym, Symbols identsym, Symbols signatures, Symbols funsym, Symbols modsym[NMODSYM], StmtArray pubsym)
{
	hd = code;
	g_mods = modsym;
	g_typesym = &typesym;
	g_nconstinit = 0;
	g_has_dynamic_globals = 0;
	g_nosubst = 0;

	FILE *fp = 0;
	size_t fsz = 0;
	fp = fopen("lib/c0.h", "r");
	if (!fp) {
		ERR("Cannot open file: lib/c0.h");
		return 0;
	}
	fseek(fp, 0, SEEK_END);
	fsz = ftell(fp);
	rewind(fp);
	if (fread(hd, 1, fsz, fp) != fsz) {
		ERR("Cannot read file: lib/c0.h");
		fclose(fp);
		return 0;
	}
	hd += fsz;
	fclose(fp);
	CODEADD("\n");

	CODEADD("// --- TYPES\n");
	Symbol *sym = (Symbol*) ftptr(&ftsym, typesym.array);
	for (int i = 0; i < typesym.nsym; i++) {
		genstmt(sym[i].stmt, NULL, 0);
		CODEADD("\n");
	}
	CODEADD("\n");

	CODEADD("// --- CONSTANTS\n");
	Symbol *symd = (Symbol*) ftptr(&ftsym, identsym.array);
	for (int i = 0; i < identsym.nsym; i++) {
		genGlobalDecl((SDecl*) ftptr(&ftast, symd[i].stmt));
	}
	CODEADD("\n");

	CODEADD("// --- FUNCTION PROTOTYPES\n");
	Symbol *symf = (Symbol*) ftptr(&ftsym, signatures.array);
	for (int i = 0; i < signatures.nsym; i++) {
		genfunprot(&pubsym, symf[i].stmt);
	}
	CODEADD("\n");

	genmod(&pubsym);
	CODEADD("\n");

	genChiInits(identsym);

	CODEADD("// --- FUNCTIONS\n");
	Symbol *funs = (Symbol*) ftptr(&ftsym, funsym.array);
	for (int i = 0; i < funsym.nsym; i++) {
		genfunbody(&pubsym, funs[i].stmt, NULL, NULL, NULL, 0);
		CODEADD("\n");
	}

	return hd - code;
}
