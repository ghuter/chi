#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

#include "token.h"
#include "lib/fatarena.h"
#include "lib/map.h"
#include "lex.h"
#include "parser.h"
#include "analyzer.h"

#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)
#define PTRNIL -1

#define TODO(message)                                                   \
    do {                                                                \
        fprintf(stderr, "TODO(%s:%d): %s\n", __FILE__, __LINE__, message); \
    } while (0)

#define ERR(...) fprintf(stderr, "ERR(%s:%d): ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__), fprintf(stderr, "\n")

#define PRINTINFO 0
#if PRINTINFO == 0
#define INFO(...) do {} while (0)
#else
#define INFO(...) fprintf(stderr, "INFO(%d): ", __LINE__), fprintf(stderr, __VA_ARGS__), fprintf(stderr, "\n")
#endif

#define TYPESTR(_type) (_type == PTRNIL ? "?" : (char*) ftptr(&ftident, _type))
#define islangtype(_type) ((typeoffset <= _type) && (_type <= typeend))
#define identstr(_ident) ((char*) ftptr(&ftident, _ident))

#define getrealtype(_type, _convtab, _nconv, _realtype)  \
	if ((_type) != PTRNIL && isgeneric(_type)) {         \
		assert(_convtab != PTRNIL);                          \
		_realtype = searchreal(_convtab,                 \
							   _nconv,                   \
							   _type);                   \
	} else {                                             \
		_realtype = _type;                               \
	}

extern int typeoffset;
extern int typeend;
extern int ident2langtype[NLANGTYPE * 3];
extern int langtype2ident[NLANGTYPE];
extern Symbols funsym;
extern Symbols identsym;
extern Symbols typesym;
extern Symbols signatures;
extern Symbols genstructsym;
extern Symbols modsym[NMODSYM];
extern SymInfo *syminfo;
extern int nsym;
static int g_loopdepth = 0;

#define ANA_MAXFILES 64
#define ANA_MAXPRIVATE 2048

static int ana_nfiles = 1;
static uint64_t ana_vis[ANA_MAXFILES] = {1};
static int ana_curfile = 0;
static struct {
	intptr orig;
	int file;
} ana_priv[ANA_MAXPRIVATE];
static int ana_npriv = 0;

void
analyzer_reset_files(int nfiles, const uint64_t *visible)
{
	if (nfiles < 1) nfiles = 1;
	if (nfiles > ANA_MAXFILES) nfiles = ANA_MAXFILES;
	ana_nfiles = nfiles;
	for (int i = 0; i < ANA_MAXFILES; i++) {
		ana_vis[i] = (i < nfiles && visible != NULL) ? visible[i] : (i == 0 ? 1ULL : 0ULL);
	}
	ana_curfile = 0;
	ana_npriv = 0;
}

void
analyzer_setfile(int file)
{
	ana_curfile = file;
}

void
analyzer_add_private(intptr orig, int file)
{
	if (ana_npriv >= ANA_MAXPRIVATE) {
		return;
	}
	ana_priv[ana_npriv].orig = orig;
	ana_priv[ana_npriv].file = file;
	ana_npriv++;
}

static Bool
ana_file_visible(int from, int to)
{
	if (from < 0 || from >= ana_nfiles || to < 0 || to >= ANA_MAXFILES) {
		return 0;
	}
	return ((ana_vis[from] >> to) & 1ULL) != 0;
}

static Bool
ana_is_private_name(intptr ident, int *owner)
{
	for (int i = 0; i < ana_npriv; i++) {
		if (ana_priv[i].orig == ident && ana_priv[i].file != ana_curfile) {
			if (owner != NULL) {
				*owner = ana_priv[i].file;
			}
			return 1;
		}
	}
	return 0;
}

static Bool
report_private_if_known(intptr ident)
{
	if (ana_is_private_name(ident, NULL)) {
		ERR("The symbol <%s> is private to its file.", identstr(ident));
		return 1;
	}
	return 0;
}


const char* langtypestrs[NLANGTYPE] = {
	[BOOL] = "bool",
	[U8]   = "u8",
	[U16]  = "u16",
	[U32]  = "u32",
	[U64]  = "u64",
	[U128] = "u128",
	[I8]   = "i8",
	[I16]  = "i16",
	[I32]  = "i32",
	[I64]  = "i64",
	[I128] = "i128",
	[F32]  = "f32",
	[F64]  = "f64",
};

static const int promotiontable[NLANGTYPE][NLANGTYPE] = {
	[BOOL] = {
		[BOOL] = BOOL,
		[U8]   = BOOL,
		[U16]  = BOOL,
		[U32]  = BOOL,
		[U64]  = BOOL,
		[U128] = BOOL,
		[I8]   = BOOL,
		[I16]  = BOOL,
		[I32]  = BOOL,
		[I64]  = BOOL,
		[I128] = BOOL,
		[F32]  = BOOL,
		[F64]  = BOOL,
	},
	[U8] = {
		[BOOL] = BOOL,
		[U8]   = U8,
		[U16]  = U16,
		[U32]  = U32,
		[U64]  = U64,
		[U128] = U128,
		[I8]   = I8,
		[I16]  = I16,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[U16] = {
		[BOOL] = BOOL,
		[U8]   = U16,
		[U16]  = U16,
		[U32]  = U32,
		[U64]  = U64,
		[U128] = U128,
		[I8]   = I16,
		[I16]  = I16,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[U32] = {
		[BOOL] = BOOL,
		[U8]   = U32,
		[U16]  = U32,
		[U32]  = U32,
		[U64]  = U64,
		[U128] = U128,
		[I8]   = I32,
		[I16]  = I32,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[U64] = {
		[BOOL] = BOOL,
		[U8]   = U64,
		[U16]  = U64,
		[U32]  = U64,
		[U64]  = U64,
		[U128] = U128,
		[I8]   = I64,
		[I16]  = I64,
		[I32]  = I64,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[U128] = {
		[BOOL] = BOOL,
		[U8]   = U128,
		[U16]  = U128,
		[U32]  = U128,
		[U64]  = U128,
		[U128] = U128,
		[I8]   = I128,
		[I16]  = I128,
		[I32]  = I128,
		[I64]  = I128,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[I8] = {
		[BOOL] = BOOL,
		[U8]   = I8,
		[U16]  = I16,
		[U32]  = I32,
		[U64]  = I64,
		[U128] = I128,
		[I8]   = I8,
		[I16]  = I16,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[I16] = {
		[BOOL] = BOOL,
		[U8]   = I16,
		[U16]  = I16,
		[U32]  = I32,
		[U64]  = I64,
		[U128] = I128,
		[I8]   = I16,
		[I16]  = I16,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[I32] = {
		[BOOL] = BOOL,
		[U8]   = I32,
		[U16]  = I32,
		[U32]  = I32,
		[U64]  = I64,
		[U128] = I128,
		[I8]   = I32,
		[I16]  = I32,
		[I32]  = I32,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[I64] = {
		[BOOL] = BOOL,
		[U8]   = I64,
		[U16]  = I64,
		[U32]  = I64,
		[U64]  = I64,
		[U128] = I128,
		[I8]   = I64,
		[I16]  = I64,
		[I32]  = I64,
		[I64]  = I64,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[I128] = {
		[BOOL] = BOOL,
		[U8]   = I128,
		[U16]  = I128,
		[U32]  = I128,
		[U64]  = I128,
		[U128] = I128,
		[I8]   = I128,
		[I16]  = I128,
		[I32]  = I128,
		[I64]  = I128,
		[I128] = I128,
		[F32]  = F32,
		[F64]  = F64,
	},
	[F32] = {
		[BOOL] = BOOL,
		[U8]   = F32,
		[U16]  = F32,
		[U32]  = F32,
		[U64]  = F32,
		[U128] = F32,
		[I8]   = F32,
		[I16]  = F32,
		[I32]  = F32,
		[I64]  = F32,
		[I128] = F32,
		[F32]  = F32,
		[F64]  = F64,
	},
	[F64] = {
		[BOOL] = BOOL,
		[U8]   = F64,
		[U16]  = F64,
		[U32]  = F64,
		[U64]  = F64,
		[U128] = F64,
		[I8]   = F64,
		[I16]  = F64,
		[I32]  = F64,
		[I64]  = F64,
		[I128] = F64,
		[F32]  = F64,
		[F64]  = F64,
	},
};

static Bool analyzefunexpr(AnalyzeCtx *ctx, intptr expr, intptr *type, int *ptrlvl, intptr typeinfo, int nsym);
static Bool analyzeimplcall(AnalyzeCtx *ctx, ECall *call, Mem *expr, SSign *fun, SModSign *sign, intptr convtab, int nconv, int nsym, intptr *type, int *ptrlvl);
static Bool impl_verify_generics(intptr ident, intptr generics, intptr *convtab, int *nconv, SModSign *sign);

void
printsymbols(FILE *fd, Symbols *syms)
{
	Symbol *sym = (Symbol*) ftptr(&ftsym, syms->array);
	for (int i = 0; i < syms->nsym; i++) {
		printstmt(fd, sym[i].stmt);
		fprintf(fd, "\n");
	}
}

void
printstmtarray(FILE *fd, StmtArray *array)
{
	intptr *stmts = (intptr*) ftptr(&ftsym, array->stmts);
	for (int i = 0; i < array->nstmt; i++) {
		printstmt(fd, stmts[i]);
		fprintf(fd, "\n");
	}
}

void
printsymbolsinfo(FILE* fd, int nsym)
{
	for (int i = nsym - 1; i >= 0; i--) {
		if (syminfo[i].cst) {
			fprintf(fd, "const ");
		}
		fprintf(fd, "%s : ", identstr(syminfo[i].ident));
		int ptrlvl = syminfo[i].ptrlvl;
		while (ptrlvl-- > 0) {
			fprintf(fd, "^");
		}

		char *type = TYPESTR(syminfo[i].type);
		fprintf(fd, "%s, ", type);
	}

	if (nsym > 0) {
		fprintf(fd, "\n");
	}
}

Symbol*
searchtopdcl(Symbols *syms, intptr ident)
{
	Symbol *sym = (Symbol*) ftptr(&ftsym, syms->array);
	for (int i = 0; i < syms->nsym; i++) {
		if (ident == sym[i].ident) {
			return sym + i;
		}
	}

	return NULL;
}

// Visibility-aware top-level lookup: declarations of the current file win,
// then public declarations from files reachable through imports.
static Symbol*
searchtopdcl_vis(Symbols *syms, intptr ident)
{
	Symbol *sym = (Symbol*) ftptr(&ftsym, syms->array);
	Symbol *fallback = NULL;
	for (int i = 0; i < syms->nsym; i++) {
		if (sym[i].ident != ident) {
			continue;
		}
		if (sym[i].file == ana_curfile) {
			return sym + i;
		}
		if (sym[i].pub && ana_file_visible(ana_curfile, sym[i].file) && fallback == NULL) {
			fallback = sym + i;
		}
	}
	return fallback;
}

static intptr
searchreal(intptr convtab, int nconv, intptr generic)
{
	SConv *c = (SConv*) ftptr(&ftast, convtab);
	if (c == NULL) {
		return PTRNIL;
	}

	for (int i = 0; i < nconv; i++) {
		if (c[i].gen == generic) {
			return c[i].real;
		}
	}

	return PTRNIL;
}

static SSign*
searchsig(intptr stmts, int nstmt, intptr ident)
{
	intptr *stmt = (intptr*) ftptr(&ftast, stmts);
	for (int i = 0; i < nstmt; i++) {
		SSign *fun = (SSign*) ftptr(&ftast, stmt[i]);
		if (fun->kind == SSIGN) {
			if (fun->ident == ident) {
				return fun;
			}
		}
	}
	return NULL;
}

static Bool
insertsyminfo(int nsym, int block, SDecl *decl)
{
	for (int i = nsym - 1; i >= block; i--) {
		if (syminfo[i].ident == decl->ident) {
			ERR("Re-declaration of <%s>.", identstr(decl->ident));
			return 0;
		}
	}

	syminfo[nsym].ident = decl->ident;
	syminfo[nsym].type = decl->type;
	syminfo[nsym].ptrlvl = decl->ptrlvl;
	syminfo[nsym].cst = decl->cst;
	syminfo[nsym].constinit = 0;
	syminfo[nsym].file = ana_curfile;
	syminfo[nsym].pub = 0;

	return 1;
}

static SymInfo*
searchsyminfo(int nsym, intptr ident)
{
	SymInfo *fallback = NULL;
	for (int i = nsym - 1; i >= 0; i--) {
		if (syminfo[i].ident == ident) {
			if (syminfo[i].file == ana_curfile) {
				return syminfo + i;
			}
			if (syminfo[i].pub && ana_file_visible(ana_curfile, syminfo[i].file) && fallback == NULL) {
				fallback = syminfo + i;
			}
		}
	}

	return fallback;
}


static SMember*
searchmember(intptr members, int nmember, intptr ident)
{
	SMember *member = (SMember*) ftptr(&ftast, members);
	for (int i = 0; i < nmember; i++) {
		if (member[i].ident == ident) {
			return member + i;
		}
	}
	return NULL;
}

static SStruct*
searchgenstruct(SModSign *sign, intptr ident)
{
	intptr *stmt = (intptr*) ftptr(&ftast, sign->stmts);
	for (int i = 0; i < sign->nstmt; i++) {
		SStruct *st = (SStruct*) ftptr(&ftast, stmt[i]);
		if (st->kind == SSTRUCT && st->ident == ident) {
			return st;
		}
	}
	return NULL;
}


static Bool
promotion(intptr type1, int ptrlvl1, intptr type2, int ptrlvl2, int *rtype, intptr *rptrlvl)
{
	// pointer + any langtype
	if (ptrlvl1 > 0 && ptrlvl2 == 0) {
		if (!islangtype(type2)) {
			ERR("No operation can be performed between <%s> and <%s>.", (char*) ftptr(&ftident, type1), (char*) ftptr(&ftident, type2));
			return 0;
		}

		// type 2 is a langtype
		LangType langtype = ident2langtype[type2 - typeoffset];
		if (langtype == F32 || langtype == F64) {
			ERR("No operation can be performed between <%s> and <%s>.", (char*) ftptr(&ftident, type1), (char*) ftptr(&ftident, type2));
			return 0;
		}

		*rtype = type1;
		*rptrlvl = ptrlvl1;
		return 1;
	}

	// pointer + any langtype
	if (ptrlvl2 > 0 && ptrlvl1 == 0) {
		if (!islangtype(type1)) {
			ERR("No operation can be performed between <%s> and <%s>.", (char*) ftptr(&ftident, type1), (char*) ftptr(&ftident, type2));
			return 0;
		}

		// type 1 is a langtype
		LangType langtype = ident2langtype[type1 - typeoffset];
		if (langtype == F32 || langtype == F64) {
			ERR("No operation can be performed between <%s> and <%s>.", (char*) ftptr(&ftident, type1), (char*) ftptr(&ftident, type2));
			return 0;
		}

		*rtype = type2;
		*rptrlvl = ptrlvl2;
		return 1;
	}

	if (ptrlvl1 > 0 && ptrlvl2 > 0) {
		ERR("No operation can be performed between pointers.");
		return 0;
	}

	if (!islangtype(type1) || !islangtype(type2)) {
		ERR("No operation can be performed between pointers.");
		return 0;
	}

	// Both are langtype.
	LangType ltype1 = ident2langtype[type1 - typeoffset];
	LangType ltype2 = ident2langtype[type2 - typeoffset];
	LangType newtype = promotiontable[ltype1][ltype2];

	*rtype = langtype2ident[newtype];
	*rptrlvl = 0;

	return 1;
}

SMember*
getstructfield(SStruct *st, intptr ident)
{
	SMember* m = (SMember*) ftptr(&ftast, st->members);
	for (int i = 0; i < st->nmember; i++) {
		if (m->ident == ident) {
			return m;
		}
		m++;
	}

	ERR("The struct <%s> as no member <%s>", identstr(st->ident), identstr(ident));
	return NULL;
}

// An expression is an lvalue if it denotes storage that can be assigned to
// or whose address can be taken.
static Bool
islvalue_expr(intptr expr)
{
	if (expr == PTRNIL) {
		return 0;
	}
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*e) {
	case EMEM:
		return 1;
	case EACCESS: {
		EAccess *ac = (EAccess*) e;
		return islvalue_expr(ac->expr);
	}
	case ESUBSCR:
		return 1;
	case EUNOP: {
		EUnop *unop = (EUnop*) e;
		return unop->op == UOP_DEREF;
	}
	default:
		return 0;
	}
}

// Verify that an assignment target is not a constant declaration. Writes
// through pointers (dereference, subscript) are allowed even when the pointer
// itself is constant.
static Bool
checkmutable(UnknownExpr *e, int nsym)
{
	switch (*e) {
	case EMEM: {
		Mem *mem = (Mem*) e;
		SymInfo *sym = searchsyminfo(nsym, mem->addr);
		if (sym == NULL) {
			if (!report_private_if_known(mem->addr)) {
				ERR("Use of the identifier <%s> which has never been declared.", identstr(mem->addr));
			}
			return 0;
		}
		if (sym->cst) {
			ERR("Trying to change the value of the <%s> constant.", identstr(sym->ident));
			return 0;
		}
		return 1;
	}
	case EACCESS: {
		EAccess *ac = (EAccess*) e;
		return checkmutable((UnknownExpr*) ftptr(&ftast, ac->expr), nsym);
	}
	case EUNOP:
	case ESUBSCR:
		return 1;
	default:
		return 1;
	}
}

static Bool
checkdup_members(SMember *m, int n)
{
	for (int i = 0; i < n; i++) {
		for (int j = 0; j < i; j++) {
			if (m[i].ident == m[j].ident) {
				ERR("Duplicate member <%s>.", identstr(m[i].ident));
				return 0;
			}
		}
	}
	return 1;
}

static Bool
isglobal_address(intptr expr)
{
	if (expr == PTRNIL) {
		return 0;
	}
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*e) {
	case EMEM:
		return 1;
	case EACCESS: {
		EAccess *ac = (EAccess*) e;
		return isglobal_address(ac->expr);
	}
	default:
		return 0;
	}
}

// Constant expressions usable as C file-scope initializers by our generator.
static Bool
isconstexpr(intptr expr, int nsym)
{
	if (expr == PTRNIL) {
		return 0;
	}
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*e) {
	case ECSTI:
	case ECSTF:
	case ECSTS:
	case ETRUE:
	case EFALSE:
		return 1;
	case EMEM: {
		// Only earlier constant globals which themselves have a constant
		// C initializer can be folded into another global initializer.
		Mem *mem = (Mem*) e;
		SymInfo *sym = searchsyminfo(nsym, mem->addr);
		return sym != NULL && sym->cst && sym->constinit;
	}
	case EACCESS:
		return ((EAccess*) e)->enumconst;
	case EBINOP: {
		EBinop *b = (EBinop*) e;
		return isconstexpr(b->left, nsym) && isconstexpr(b->right, nsym);
	}
	case EUNOP: {
		EUnop *u = (EUnop*) e;
		if (u->op == UOP_SIZEOF) {
			return 1;
		}
		if (u->op == UOP_AT) {
			return isglobal_address(u->expr);
		}
		if (u->op == UOP_DEREF) {
			return 0;
		}
		return isconstexpr(u->expr, nsym);
	}
	case ECAST: {
		ECast *c = (ECast*) e;
		return isconstexpr(c->expr, nsym);
	}
	case ESTRUCT: {
		EStruct *st = (EStruct*) e;
		EElem *elems = (EElem*) ftptr(&ftast, st->elems);
		for (int i = 0; i < st->nelem; i++) {
			if (!isconstexpr(elems[i].expr, nsym)) {
				return 0;
			}
		}
		return 1;
	}
	default:
		return 0;
	}
}

static Bool
istypedefined(intptr type)
{
	return ((typeoffset <= type) && (type <= typeend))
	       || searchtopdcl_vis(&typesym, type) != NULL;
}

static Bool
isgeneric(intptr type)
{
	if (type == PTRNIL) {
		return 0;
	}
	const char* str = identstr(type);
	return isupper(str[0]) && str[1] == '\0';
}

static void
append_escaped(char *buf, int *off, size_t cap, const char *s)
{
	while (*s != '\0' && (size_t)*off + 2 < cap) {
		if (*s == '_') {
			buf[(*off)++] = '_';
			buf[(*off)++] = 'u';
		} else {
			buf[(*off)++] = *s;
		}
		s++;
	}
}

// Canonical C name of a monomorphized signature type or vtable:
//   base1 [__base2] [__arg0]...
// with '_' escaped to '_u' inside mangled segments.  Returns -1 when the
// signature has no generic parameters or the concrete arguments are unknown.
intptr
chi_inst_cname(intptr base1, intptr base2, SModSign *sign, intptr convtab, int nconv)
{
	if (sign == NULL || sign->generics == PTRNIL || convtab == PTRNIL || convtab < 0) {
		return -1;
	}
	SGenerics *g = (SGenerics*) ftptr(&ftast, sign->generics);
	if (g == NULL || g->ngen <= 0 || nconv < g->ngen) {
		return -1;
	}
	char buf[2048];
	int off = 0;
	append_escaped(buf, &off, sizeof(buf), identstr(base1));
	if (base2 != -1) {
		if (off + 2 >= (int)sizeof(buf)) return -1;
		buf[off++] = '_';
		buf[off++] = '_';
		append_escaped(buf, &off, sizeof(buf), identstr(base2));
	}
	intptr *gens = (intptr*) ftptr(&ftast, g->generics);
	for (int i = 0; i < g->ngen; i++) {
		intptr real = searchreal(convtab, nconv, gens[i]);
		if (real == PTRNIL || real <= 0 || isgeneric(real)) {
			return -1;
		}
		if (off + 2 >= (int)sizeof(buf)) return -1;
		buf[off++] = '_';
		buf[off++] = '_';
		append_escaped(buf, &off, sizeof(buf), identstr(real));
	}
	buf[off] = '\0';
	Str s = { .data = (uint8_t*) buf, .len = (size_t) off };
	return stri_insert(s);
}

typedef struct {
	intptr cname;
	SModSign *sign;
	intptr struct_ident;
	intptr convtab;
	int nconv;
} InstTypeInfo;

#define ANA_MAXINSTTYPE 256
static InstTypeInfo ana_insttypes[ANA_MAXINSTTYPE];
static int ana_ninsttypes = 0;

static intptr
canon_inst_struct(SModSign *sign, intptr type, intptr convtab, int nconv)
{
	if (sign == NULL || sign->generics == PTRNIL || convtab == PTRNIL || convtab < 0) {
		return type;
	}
	if (searchgenstruct(sign, type) == NULL) {
		return type;
	}
	intptr cname = chi_inst_cname(sign->ident, type, sign, convtab, nconv);
	if (cname < 0) {
		return type;
	}
	for (int i = 0; i < ana_ninsttypes; i++) {
		if (ana_insttypes[i].cname == cname) {
			return cname;
		}
	}
	if (ana_ninsttypes < ANA_MAXINSTTYPE) {
		ana_insttypes[ana_ninsttypes++] = (InstTypeInfo) {
			.cname = cname, .sign = sign, .struct_ident = type,
			.convtab = convtab, .nconv = nconv,
		};
	}
	return cname;
}

static InstTypeInfo*
find_insttype(intptr cname)
{
	for (int i = 0; i < ana_ninsttypes; i++) {
		if (ana_insttypes[i].cname == cname) {
			return &ana_insttypes[i];
		}
	}
	return NULL;
}

Bool
chi_is_inst_type(intptr type)
{
	return find_insttype(type) != NULL;
}

static void
resolve_inst_member(InstTypeInfo *it, intptr mtype, int mptrlvl, intptr *out, int *outptrlvl)
{
	intptr t = mtype;
	if (isgeneric(t)) {
		intptr real = searchreal(it->convtab, it->nconv, t);
		if (real != PTRNIL && real > 0) {
			t = real;
		}
	} else if (searchgenstruct(it->sign, t) != NULL) {
		t = canon_inst_struct(it->sign, t, it->convtab, it->nconv);
	}
	*out = t;
	*outptrlvl = mptrlvl;
}

int
searchdotchi(const char* str)
{
	int i = 0;
	while (str[i] != 0) {
		if (str[i] == '.' && str[i+1] == 'c' && str[i+2] == 'h' && str[i+3] == 'i' && str[i+4] == '\0') {
			return i;
		}
		i++;
	}
	return -1;
}

Bool
analyseimport(StmtArray *imports)
{
	intptr *stmts = (intptr*) ftptr(&ftsym, imports->stmts);
	for (int i = 0; i < imports->nstmt; i++) {
		SImport *import = (SImport*) ftptr(&ftast, stmts[i]);
		assert(import->kind == SIMPORT);

		const char *path = (char*) ftptr(&ftlit, import->lit);
		if (access(path, F_OK) != 0) {
			ERR("The imported file \"%s\" can't be accessed.", path);
			return 0;
		}

		int dot = searchdotchi(path);
		if (dot < 0) {
			ERR("The imported file \"%s\" isn't a `.chi` file.", path);
			return 0;
		}

		ERR("Imports are not implemented yet: \"%s\".", path);
		return 0;
	}

	return 1;
}

static SEnum*
searchenumtype(intptr type)
{
	if (type == PTRNIL) {
		return NULL;
	}
	Symbol *s = searchtopdcl_vis(&typesym, type);
	if (s == NULL) {
		return NULL;
	}
	UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, s->stmt);
	if (*u != SENUM) {
		return NULL;
	}
	return (SEnum*) u;
}

static Bool
isenumtype(intptr type)
{
	return searchenumtype(type) != NULL;
}

static Bool
evalint(intptr expr, int64_t *out)
{
	if (expr == PTRNIL) {
		return 0;
	}
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*e) {
	case ECSTI: {
		Csti *c = (Csti*) e;
		*out = *((int64_t*) ftptr(&ftimmed, c->addr));
		return 1;
	}
	case EUNOP: {
		EUnop *u = (EUnop*) e;
		int64_t v = 0;
		switch (u->op) {
		case UOP_SUB:
			if (!evalint(u->expr, &v)) return 0;
			*out = -v;
			return 1;
		case UOP_BNOT:
			if (!evalint(u->expr, &v)) return 0;
			*out = ~v;
			return 1;
		case UOP_LNOT:
			if (!evalint(u->expr, &v)) return 0;
			*out = !v;
			return 1;
		default:
			return 0;
		}
	}
	case EBINOP: {
		EBinop *b = (EBinop*) e;
		int64_t l = 0, r = 0;
		if (!evalint(b->left, &l) || !evalint(b->right, &r)) {
			return 0;
		}
		switch (b->op) {
		case OP_MUL: *out = l * r; return 1;
		case OP_DIV: if (r == 0) return 0; *out = l / r; return 1;
		case OP_MOD: if (r == 0) return 0; *out = l % r; return 1;
		case OP_ADD: *out = l + r; return 1;
		case OP_SUB: *out = l - r; return 1;
		case OP_LSHIFT: if (r < 0 || r >= 64) return 0; *out = (int64_t)((uint64_t)l << r); return 1;
		case OP_RSHIFT: if (r < 0 || r >= 64) return 0; *out = l >> r; return 1;
		case OP_LT: *out = l < r; return 1;
		case OP_GT: *out = l > r; return 1;
		case OP_LE: *out = l <= r; return 1;
		case OP_GE: *out = l >= r; return 1;
		case OP_EQUAL: *out = l == r; return 1;
		case OP_NEQUAL: *out = l != r; return 1;
		case OP_BAND: *out = l & r; return 1;
		case OP_BXOR: *out = l ^ r; return 1;
		case OP_BOR: *out = l | r; return 1;
		case OP_LAND: *out = l && r; return 1;
		case OP_LOR: *out = l || r; return 1;
		default: return 0;
		}
	}
	case ECAST: {
		ECast *c = (ECast*) e;
		return evalint(c->expr, out);
	}
	default:
		return 0;
	}
}

static Bool
analyzeenum(SEnum *en)
{
	if (isgeneric(en->ident)) {
		ERR("Invalid enum name <%s>, one letter upper names are reserved for generic names.", identstr(en->ident));
		return 0;
	}
	SEnumMember *members = (SEnumMember*) ftptr(&ftast, en->members);
	for (int i = 0; i < en->nmember; i++) {
		for (int j = 0; j < i; j++) {
			if (members[i].ident == members[j].ident) {
				ERR("Duplicate enum member <%s> in <%s>.", identstr(members[i].ident), identstr(en->ident));
				return 0;
			}
		}
	}
	int64_t next = 0;
	for (int i = 0; i < en->nmember; i++) {
		int64_t val = next;
		if (members[i].expr != -1) {
			if (!evalint(members[i].expr, &val)) {
				ERR("The value of enum member <%s> must be an integer constant expression.", identstr(members[i].ident));
				return 0;
			}
		}
		if (val < INT32_MIN || val > INT32_MAX) {
			ERR("The value of enum member <%s> doesn't fit in an i32.", identstr(members[i].ident));
			return 0;
		}
		members[i].value = val;
		next = val + 1;
	}
	return 1;
}

static Bool byval_cycle_global(intptr ident, intptr *path, int depth);
static Bool byval_cycle_sig(SModSign *sign, intptr ident, intptr *path, int depth);

static Bool
analyzestructtype(SStruct *stmt)
{
	if (isgeneric(stmt->ident)) {
		ERR("Invalid struct name <%s>, one letter upper names are reserved for generic names.", identstr(stmt->ident));
		return 0;
	}

	SMember *members = (SMember*) ftptr(&ftast, stmt->members);
	if (!checkdup_members(members, stmt->nmember)) {
		return 0;
	}
	for (int i = 0; i < stmt->nmember; i++) {
		intptr type = members[i].type;
		if (!istypedefined(type)) {
			ERR("Type <%s> used in <%s> but never declared", (char*) ftptr(&ftident, type), (char*) ftptr(&ftident, stmt->ident));
			return 0;
		}
	}
	intptr path[64];
	path[0] = stmt->ident;
	if (!byval_cycle_global(stmt->ident, path, 1)) {
		return 0;
	}
	return 1;
}

static Bool
byval_cycle_global(intptr ident, intptr *path, int depth)
{
	Symbol *sym = searchtopdcl_vis(&typesym, ident);
	if (sym == NULL) {
		return 1;
	}
	UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, sym->stmt);
	if (*u != SSTRUCT) {
		return 1;
	}
	SStruct *st = (SStruct*) u;
	SMember *members = (SMember*) ftptr(&ftast, st->members);
	for (int i = 0; i < st->nmember; i++) {
		if (members[i].ptrlvl != 0) {
			continue;
		}
		intptr dep = members[i].type;
		Symbol *ds = searchtopdcl_vis(&typesym, dep);
		if (ds == NULL) {
			continue;
		}
		UnknownStmt *du = (UnknownStmt*) ftptr(&ftast, ds->stmt);
		if (*du != SSTRUCT) {
			continue;
		}
		for (int j = 0; j < depth; j++) {
			if (path[j] == dep) {
				ERR("Recursive by-value struct <%s> is not allowed.", identstr(ident));
				return 0;
			}
		}
		if (depth >= 64) {
			ERR("Recursive by-value struct <%s> is too deep or cyclic.", identstr(ident));
			return 0;
		}
		path[depth] = dep;
		if (!byval_cycle_global(dep, path, depth + 1)) {
			return 0;
		}
	}
	return 1;
}

static Bool
byval_cycle_sig(SModSign *sign, intptr ident, intptr *path, int depth)
{
	SStruct *st = searchgenstruct(sign, ident);
	if (st == NULL) {
		return 1;
	}
	SMember *members = (SMember*) ftptr(&ftast, st->members);
	for (int i = 0; i < st->nmember; i++) {
		if (members[i].ptrlvl != 0) {
			continue;
		}
		intptr dep = members[i].type;
		if (searchgenstruct(sign, dep) == NULL) {
			continue;
		}
		for (int j = 0; j < depth; j++) {
			if (path[j] == dep) {
				ERR("Recursive by-value struct <%s> is not allowed.", identstr(ident));
				return 0;
			}
		}
		if (depth >= 64) {
			ERR("Recursive by-value struct <%s> is too deep or cyclic.", identstr(ident));
			return 0;
		}
		path[depth] = dep;
		if (!byval_cycle_sig(sign, dep, path, depth + 1)) {
			return 0;
		}
	}
	return 1;
}

Bool
analyzetype(UnknownStmt *stmt)
{
	switch (*stmt) {
	case SSTRUCT:
		return analyzestructtype((SStruct*) stmt);
	case SENUM:
		return analyzeenum((SEnum*) stmt);
	default:
		ERR("Unexpected type declaration <%s>.", stmtstrs[*stmt]);
		return 0;
	}
}

Bool
analyzeglobalcst(SDecl *decl, int nelem, int file, Bool pub)
{
	intptr type = PTRNIL;
	int ptrlvl = 0;

	if (!analyzefunexpr(NULL, decl->expr, &type, &ptrlvl, decl->type, nelem)) {
		ERR("Error when computing a toplevel declaration");
		return 0;
	}

	if (decl->type != PTRNIL && (type != decl->type || ptrlvl != decl->ptrlvl)) {
		ERR("The type provided by the user doesn't match the computed one.");
		ERR("<%s  ptrlvl(%d)> != <%s ptrlvl(%d)>", identstr(decl->type), decl->ptrlvl, identstr(type), ptrlvl);
		return 0;
	}

	Bool ci = isconstexpr(decl->expr, nelem);
	decl->type = type;
	decl->ptrlvl = ptrlvl;
	decl->constinit = ci;

	syminfo[nelem].type = decl->type;
	syminfo[nelem].ptrlvl = decl->ptrlvl;
	syminfo[nelem].ident = decl->ident;
	syminfo[nelem].cst = decl->cst;
	syminfo[nelem].constinit = ci;
	syminfo[nelem].file = file;
	syminfo[nelem].pub = pub;

	return 1;
}

static Bool
analyzebinop(AnalyzeCtx *ctx, EBinop *binop, intptr *type, int *ptrlvl, intptr typeinfo, int nsym)
{
	intptr type1 = PTRNIL;
	int ptrlvl1 = 0;

	intptr type2 = PTRNIL;
	int ptrlvl2 = 0;

	switch (binop->op) {
	// accepts all kind of system type.
	case OP_MUL:
	case OP_DIV:
	case OP_MOD:
	case OP_ADD:
	case OP_SUB:
		INFO("Normal ops");

		if (!analyzefunexpr(ctx, binop->left, &type1, &ptrlvl1, typeinfo, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (!analyzefunexpr(ctx, binop->right, &type2, &ptrlvl2, typeinfo, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (isenumtype(type1) || isenumtype(type2)) {
			ERR("Enum values must be cast to an integer type with `as` before arithmetic.");
			return 0;
		}

		if (type1 == langtype2ident[BOOL] || type2 == langtype2ident[BOOL]) {
			ERR("Incompatible op <%s> with expressions left: <%s ptrlvl(%d)>, right: <%s ptrlvl(%d)>.", opstrs[binop->op], identstr(type1), ptrlvl1, identstr(type2), ptrlvl2);
			return 0;
		}

		if (!promotion(type1, ptrlvl1, type2, ptrlvl2, &binop->type, &binop->ptrlvl)) {
			ERR("Error when promoting the type of a const declaration binop.");
			return 0;
		}
		assert(binop->type != 0);

		if (binop->ptrlvl > 0) {
			// Only pointer + integer and pointer - integer are valid.
			if (binop->op != OP_ADD && binop->op != OP_SUB) {
				ERR("Incompatible op <%s> with a pointer.", opstrs[binop->op]);
				return 0;
			}
			if (binop->op == OP_SUB && ptrlvl1 == 0 && ptrlvl2 > 0) {
				ERR("Cannot subtract a pointer from an integer.");
				return 0;
			}
		} else if (binop->op == OP_MOD) {
			LangType ltype = ident2langtype[binop->type - typeoffset];
			if (ltype == F32 || ltype == F64) {
				ERR("Incompatible op %% with float expressions.");
				return 0;
			}
		}

		binop->optype = binop->type;
		binop->optrlvl = binop->ptrlvl;

		*type = binop->type;
		*ptrlvl = binop->ptrlvl;
		INFO("ptrlvl: %d", *ptrlvl);
		return 1;

	// Comparisons and logical operators produce a bool.
	case OP_LT:
	case OP_GT:
	case OP_LE:
	case OP_GE:
	case OP_EQUAL:
	case OP_NEQUAL:
	case OP_LAND:
	case OP_LOR:
		INFO("compare ops");
		if (!analyzefunexpr(ctx, binop->left, &type1, &ptrlvl1, PTRNIL, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (!analyzefunexpr(ctx, binop->right, &type2, &ptrlvl2, PTRNIL, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (ptrlvl1 > 0 || ptrlvl2 > 0) {
			// Both operands must have the same pointer type.
			if (ptrlvl1 != ptrlvl2 || type1 != type2) {
				ERR("Impossible to compare two things with a different types.");
				ERR("<%s  ptrlvl(%d)> != <%s ptrlvl(%d)>", identstr(type1), ptrlvl1, identstr(type2), ptrlvl2);
				return 0;
			}
			binop->optype = type1;
			binop->optrlvl = ptrlvl1;
		} else if (isenumtype(type1) || isenumtype(type2)) {
			if (binop->op == OP_LAND || binop->op == OP_LOR) {
				ERR("Logical operators require bool expressions.");
				return 0;
			}
			if (!isenumtype(type1) || !isenumtype(type2)) {
				ERR("Cannot compare an enum value with a non-enum value; use an explicit cast.");
				return 0;
			}
			if (type1 != type2) {
				ERR("Cannot compare values of different enum types <%s> and <%s>.", identstr(type1), identstr(type2));
				return 0;
			}
			// Lower to the underlying i32 comparison helpers.
			binop->optype = langtype2ident[I32];
			binop->optrlvl = 0;
		} else {
			if (!islangtype(type1) || !islangtype(type2)) {
				ERR("Error, comparisons can only be done on scalar types or pointers.");
				return 0;
			}
			if (!promotion(type1, ptrlvl1, type2, ptrlvl2, &binop->optype, &binop->optrlvl)) {
				ERR("Error when promoting the operand types of a comparison.");
				return 0;
			}
		}

		binop->type = langtype2ident[BOOL];
		binop->ptrlvl = 0;

		*type = binop->type;
		*ptrlvl = binop->ptrlvl;
		INFO("ptrlvl: %d", *ptrlvl);
		return 1;

	// bit ops
	case OP_LSHIFT:
	case OP_RSHIFT:
	case OP_BAND:
	case OP_BXOR:
	case OP_BOR:
		INFO("Bit ops");
		if (!analyzefunexpr(ctx, binop->left, &type1, &ptrlvl1, typeinfo, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (!analyzefunexpr(ctx, binop->right, &type2, &ptrlvl2, typeinfo, nsym)) {
			ERR("Error when computing the type of a const declaration binop.");
			return 0;
		}

		if (isenumtype(type1) || isenumtype(type2)) {
			ERR("Enum values must be cast to an integer type with `as` before bit operations.");
			return 0;
		}

		if (type1 == langtype2ident[BOOL] || type2 == langtype2ident[BOOL]) {
			ERR("Incompatible op <%s> with a bool expression.", opstrs[binop->op]);
			return 0;
		}

		if (!promotion(type1, ptrlvl1, type2, ptrlvl2, &binop->type, &binop->ptrlvl)) {
			ERR("Error when promoting the type of a const declaration binop.");
			return 0;
		}

		if (!islangtype(binop->type) || binop->ptrlvl > 0) {
			ERR("Error, bit ops can only be done on integer types.");
			return 0;
		}

		LangType ltype = ident2langtype[binop->type - typeoffset];
		if (ltype == F32 || ltype == F64 || ltype == BOOL) {
			ERR("Incompatible op <%s> with expressions left: <%s ptrlvl(%d)>, right: <%s ptrlvl(%d)>.", opstrs[binop->op], identstr(type1), ptrlvl1, identstr(type2), ptrlvl2);
			return 0;
		}

		binop->optype = binop->type;
		binop->optrlvl = 0;

		*type = binop->type;
		*ptrlvl = binop->ptrlvl;
		INFO("ptrlvl: %d", *ptrlvl);
		return 1;


	default:
		ERR("Unreachable op <%s>.", opstrs[binop->op]);
		return 0;
	}

	ERR("Unreachable code.");
	return 0;
}

static Bool
analyzeunop(AnalyzeCtx *ctx, EUnop *unop, intptr *type, int *ptrlvl, intptr typeinfo, int nsym)
{
	switch (unop->op) {
	case UOP_SUB: {
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, typeinfo, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		if (unop->ptrlvl > 0 || !islangtype(unop->type)) {
			ERR("Error the unop <%s> can't be used on a pointer.", uopstrs[unop->op]);
			return 0;
		}

		LangType ltype = ident2langtype[unop->type - typeoffset];
		if (ltype == BOOL) {
			ERR("Error the unop <%s> can't be used on a bool.", uopstrs[unop->op]);
			return 0;
		}

		*type = unop->type;
		*ptrlvl = unop->ptrlvl;
		return 1;
	}
	case UOP_LNOT: {
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, PTRNIL, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		if (unop->ptrlvl == 0 && !islangtype(unop->type)) {
			ERR("Error the unop <%s> can't be used on a struct.", uopstrs[unop->op]);
			return 0;
		}

		unop->type = langtype2ident[BOOL];
		unop->ptrlvl = 0;
		*type = unop->type;
		*ptrlvl = 0;
		return 1;
	}
	case UOP_BNOT: {
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, typeinfo, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		if (unop->ptrlvl > 0 || !islangtype(unop->type)) {
			ERR("Error the unop <%s> can't be used on a pointer.", uopstrs[unop->op]);
			return 0;
		}

		LangType ltype = ident2langtype[unop->type - typeoffset];
		if (ltype == BOOL || ltype == F32 || ltype == F64) {
			ERR("Error the unop <%s> can only be used on integer types.", uopstrs[unop->op]);
			return 0;
		}

		*type = unop->type;
		*ptrlvl = 0;
		return 1;
	}
	case UOP_DEREF:
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, PTRNIL, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		if (isgeneric(unop->type)) {
			ERR("Cannot deref a generic <%s>.", identstr(unop->type));
			return 0;
		}

		if (unop->ptrlvl < 1) {
			ERR("Trying to deref a non ptr.");
			return 0;
		}

		*type = unop->type;
		*ptrlvl = (--unop->ptrlvl);

		return 1;
	case UOP_AT:
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, typeinfo, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		if (!islvalue_expr(unop->expr)) {
			ERR("Cannot take the address of a non-lvalue expression.");
			return 0;
		}

		*type = unop->type;
		*ptrlvl = (++unop->ptrlvl);

		return 1;
	case UOP_SIZEOF:
		// Support sizeof(<type>) when the operand is an identifier that is
		// not a variable in scope.
		{
			UnknownExpr *operand = (UnknownExpr*) ftptr(&ftast, unop->expr);
			if (*operand == EMEM) {
				Mem *mem = (Mem*) operand;
				if (searchsyminfo(nsym, mem->addr) == NULL) {
					intptr t = mem->addr;
					Bool istype = (islangtype(t) || istypedefined(t));
					if (!istype && ctx != NULL && ctx->sign != NULL) {
						istype = (searchgenstruct(ctx->sign, t) != NULL);
						if (!istype && ctx->sign->generics != PTRNIL) {
							SGenerics *sg = (SGenerics*) ftptr(&ftast, ctx->sign->generics);
							intptr *gn = (intptr*) ftptr(&ftast, sg->generics);
							for (int gi = 0; gi < sg->ngen; gi++) {
								if (gn[gi] == t) {
									istype = 1;
									break;
								}
							}
						}
					}
					if (!istype && searchtopdcl(&genstructsym, t) != NULL) {
						istype = 1;
					}
					if (istype) {
						unop->istype = 1;
						unop->ttype = t;
						unop->tptrlvl = 0;
						unop->type = langtype2ident[U64];
						unop->ptrlvl = 0;
						*type = unop->type;
						*ptrlvl = 0;
						return 1;
					}
				}
			}
		}
		if (!analyzefunexpr(ctx, unop->expr, &unop->type, &unop->ptrlvl, PTRNIL, nsym)) {
			ERR("Error when computing an unop <%s>.", uopstrs[unop->op]);
			return 0;
		}

		unop->type = langtype2ident[U64];
		unop->ptrlvl = 0;
		*type = unop->type;
		*ptrlvl = 0;

		return 1;
	default:
		ERR("Unreachable unop op <%d>.", unop->op);
		return 0;
	}

	ERR("Unreachable code.");
	return 0;
}

static SStruct*
find_param_struct(AnalyzeCtx *ctx, intptr ident, SModSign **out_sign, SSignature **out_param)
{
	if (ctx == NULL || ctx->sign == NULL || ctx->sign->signatures == PTRNIL) {
		return NULL;
	}
	SSignatures *params = (SSignatures*) ftptr(&ftast, ctx->sign->signatures);
	SSignature *p = (SSignature*) ftptr(&ftast, params->signs);
	for (int i = 0; i < params->nsign; i++) {
		Symbol *ms = searchtopdcl_vis(modsym + MODSIGN, p[i].signature);
		if (ms == NULL) {
			continue;
		}
		SModSign *psign = (SModSign*) ftptr(&ftast, ms->stmt);
		SStruct *st = searchgenstruct(psign, ident);
		if (st != NULL) {
			if (out_sign) *out_sign = psign;
			if (out_param) *out_param = &p[i];
			return st;
		}
	}
	return NULL;
}

static Symbol*
searchstruct(AnalyzeCtx *ctx, intptr ident)
{
	Symbol *sym = searchtopdcl_vis(&typesym, ident);
	if (sym == NULL) {
		if (report_private_if_known(ident)) {
			return NULL;
		}
		sym = searchtopdcl(&genstructsym, ident);
		if (sym == NULL) {
			ERR("The struct <%s> is used but never declared.", identstr(ident));
			return NULL;
		}

		if (ctx == NULL) {
			ERR("The generic struct <%s> can't be initialized outside of it's module.", identstr(ident));
			return NULL;
		}

		SStruct *gst = searchgenstruct(ctx->sign, ident);
		if (gst == NULL) {
			SStruct *pst = find_param_struct(ctx, ident, NULL, NULL);
			if (pst != NULL) {
				intptr off = ftidx(&ftast, (const uint8_t*) pst);
				Symbol *gs = (Symbol*) ftptr(&ftsym, genstructsym.array);
				for (int i = 0; i < genstructsym.nsym; i++) {
					if (gs[i].stmt == off) {
						return gs + i;
					}
				}
			}
			ERR("The generic struct <%s> ins't defined in the signature <%s>.", identstr(ident), identstr(ctx->sign->ident));
			return NULL;
		}
	} else {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, sym->stmt);
		if (*u != SSTRUCT) {
			ERR("The type <%s> is not a struct.", identstr(ident));
			return NULL;
		}
	}
	return sym;
}

static SModSign*
searchmodsign(intptr realmod, intptr *convtab, int *nconv)
{
	// search among the impls.
	Symbol *sym = searchtopdcl_vis(modsym + MODIMPL, realmod);
	intptr generics = PTRNIL;
	// search among the definitions.
	if (sym == NULL) {
		sym = searchtopdcl_vis(modsym + MODDEF, realmod);
		if (sym == NULL) {
			ERR("The signature <%s> is never declared.", identstr(realmod));
			return 0;
		}

		SModDef *def = (SModDef*) ftptr(&ftast, sym->stmt);
		assert(def->kind == SMODDEF);
		sym = searchtopdcl_vis(modsym + MODSKEL, def->skeleton);

		if (sym == NULL) {
			ERR("Error in the definition <%s>.", identstr(realmod));
			return 0;
		}

		SModSkel *skel = (SModSkel*) ftptr(&ftast, sym->stmt);
		assert(skel->kind == SMODSKEL || skel->kind == SDECLMODSKEL);
		sym = searchtopdcl_vis(modsym + MODSIGN, skel->signature);

		*convtab = def->convtab;
		*nconv = def->nconv;
		generics = def->generics;
	} else {
		SModImpl *impl = (SModImpl*) ftptr(&ftast, sym->stmt);
		assert(impl->kind == SMODIMPL || impl->kind == SDECLMODIMPL);
		sym = searchtopdcl_vis(modsym + MODSIGN, impl->signature);

		*convtab = impl->convtab;
		*nconv = impl->nconv;
		generics = impl->generics;
	}

	if (sym == NULL) {
		ERR("Impossible to find the signature of the module <%s>.", identstr(realmod));
		return 0;
	}

	SModSign *sign = (SModSign*) ftptr(&ftast, sym->stmt);
	assert(sign->kind == SMODSIGN);

	// A module called from a global initializer may be analyzed before the
	// module's own analysis pass. Build its generic conversion table lazily.
	if (sign->generics != PTRNIL && (*convtab == PTRNIL || *convtab < 0)) {
		if (!impl_verify_generics(realmod, generics, convtab, nconv, sign)) {
			return 0;
		}
	}

	return sign;
}

static Bool
analyzestruct(AnalyzeCtx *ctx, EStruct *st, intptr *type, int nsym)
{
	*type = st->ident;

	Symbol *sym = searchstruct(ctx, st->ident);
	if (sym == NULL) {
		ERR("The struct <%s> is used but never declared.", identstr(st->ident));
		return 0;
	}

	SStruct *sdecl = (SStruct*) ftptr(&ftast, sym->stmt);
	EElem *elem = (EElem*) ftptr(&ftast, st->elems);
	EElem *allelem = elem;
	for (int i = 0; i < st->nelem; i++) {
		for (int j = 0; j < i; j++) {
			if (allelem[j].ident == elem->ident) {
				ERR("Duplicate field <%s> in the struct literal <%s>.", identstr(elem->ident), identstr(st->ident));
				return 0;
			}
		}
		SMember* m = getstructfield(sdecl, elem->ident);
		if (m == NULL) {
			ERR("Error, unknown identifier <%s> in the struct <%s>", identstr(elem->ident), identstr(sdecl->ident));
			return 0;
		}

		intptr realtype = m->type;
		if (ctx != NULL && ctx->impl != NULL) {
			getrealtype(m->type, ctx->impl->convtab, ctx->impl->nconv, realtype);
			assert(realtype > 0);
		}

		if (!analyzefunexpr(ctx, elem->expr, &elem->type, &elem->ptrlvl, realtype, nsym)) {
			ERR("Error when computing the type of a struct expression.");
			return 0;
		}

		if (realtype != elem->type || m->ptrlvl != elem->ptrlvl) {
			ERR("The struct field <%s.%s> needs <%s ptrlvl(%d)> but it found <%s ptrlvl(%d)>",
			    identstr(st->ident), identstr(elem->ident), identstr(realtype), m->ptrlvl, identstr(elem->type), elem->ptrlvl);
			return 0;
		}
		elem++;
	}
	return 1;
}

static intptr
target_call_type(SModSign *sign, intptr type, intptr convtab, int nconv, Bool concrete)
{
	if (type == PTRNIL) {
		return PTRNIL;
	}
	if (isgeneric(type)) {
		intptr real = type;
		getrealtype(type, convtab, nconv, real);
		return real;
	}
	if (concrete && sign != NULL) {
		return canon_inst_struct(sign, type, convtab, nconv);
	}
	return type;
}

static Bool
analyzesignparams(AnalyzeCtx *ctx, intptr callparams, int ncallparam, intptr identmod, SSign *fun, SModSign *sign, intptr convtab, int nconv, Bool concrete, int nsym)
{
	intptr *exprs = (intptr*) ftptr(&ftast, callparams);
	SMember *params = (SMember*) ftptr(&ftast, fun->params);

	if (ncallparam != fun->nparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", ncallparam, identstr(identmod), fun->nparam);
		return 0;
	}
	for (int i = 0; i < ncallparam; i++) {
		intptr realtype = target_call_type(sign, params[i].type, convtab, nconv, concrete);
		assert(realtype > 0);

		intptr type = PTRNIL;
		int ptrlvl = 0;
		if (!analyzefunexpr(ctx, exprs[i], &type, &ptrlvl, realtype, nsym)) {
			ERR("Error when parsing the expression in a fun call expression.");
			return 0;
		}

		if (type != realtype || ptrlvl != params[i].ptrlvl) {
			ERR("The expression type used as the param <%s> of the function <%s> in the module <%s> doesn't match.",
			    identstr(params[i].ident), identstr(fun->ident), identstr(identmod));
			ERR("Found <%s ptrlvl(%d)> but expects <%s ptrlvl(%d)>.", identstr(type), ptrlvl, identstr(realtype), params[i].ptrlvl);

			return 0;
		}
	}

	return 1;
}

static Bool
analyzesignreturn(ECall *call, Mem *expr, SSign *fun, SModSign *sign, intptr convtab, int nconv, Bool concrete, intptr *type, int *ptrlvl)
{
	intptr realtype = target_call_type(sign, fun->type, convtab, nconv, concrete);
	assert(realtype != PTRNIL || fun->type == PTRNIL);

	call->type = realtype;
	call->ptrlvl = fun->ptrlvl;
	*type = realtype;
	*ptrlvl = fun->ptrlvl;
	if (fun->nparam != call->nparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", call->nparam, identstr(expr->addr), fun->nparam);
		return 0;
	}

	return 1;
}

static intptr
convgen(SGenerics *from, SGenerics *to, intptr type)
{
	assert(from->ngen == to->ngen);

	intptr *f = (intptr*) ftptr(&ftast, from->generics);
	intptr *t = (intptr*) ftptr(&ftast, to->generics);
	for (int i = 0; i < from->ngen; i++) {
		if (f[i] == type) {
			return t[i];
		}
	}

	assert("Unreachable");
	return PTRNIL;
}
static Bool
analyzeskelreturn(ECall *call, Mem *expr, SSign *fun, SGenerics *skelgen, SGenerics *signgen, intptr *type, int *ptrlvl)
{
	intptr realtype = fun->type;
	if (isgeneric(fun->type)) {
		realtype = convgen(signgen, skelgen, fun->type);
	}

	call->type = realtype;
	call->ptrlvl = fun->ptrlvl;
	*type = realtype;
	*ptrlvl = fun->ptrlvl;

	if (fun->nparam != call->nparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", call->nparam, identstr(expr->addr), fun->nparam);
		return 0;
	}

	return 1;
}

static Bool
analyzeskelparams(AnalyzeCtx *ctx, intptr callparams, int ncallparam, intptr identmod, SSign *fun, SGenerics *skelgen, SGenerics *signgen, int nsym)
{
	intptr *exprs = (intptr*) ftptr(&ftast, callparams);
	SMember *params = (SMember*) ftptr(&ftast, fun->params);

	if (ncallparam != fun->nparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", ncallparam, identstr(identmod), fun->nparam);
		return 0;
	}
	for (int i = 0; i < ncallparam; i++) {
		intptr realtype = params[i].type;
		if (isgeneric(realtype)) {
			realtype = convgen(signgen, skelgen, realtype);
		}

		intptr type = PTRNIL;
		int ptrlvl = 0;
		if (!analyzefunexpr(ctx, exprs[i], &type, &ptrlvl, realtype, nsym)) {
			ERR("Error when parsing the expression in a fun call expression.");
			return 0;
		}

		if (type != realtype || ptrlvl != params[i].ptrlvl) {
			ERR("The expression type used as the param <%s> of the function <%s> in the module <%s> doesn't match.",
			    identstr(params[i].ident), identstr(fun->ident), identstr(identmod));
			ERR("Found <%s ptrlvl(%d)> but expects <%s ptrlvl(%d)>.", identstr(type), ptrlvl, identstr(realtype), params[i].ptrlvl);

			return 0;
		}
	}

	return 1;
}

static SSign*
searchtopcall(intptr identfun, intptr identmod, intptr *convtab, int *nconv, SModSign **outsign)
{
	SModSign *sign = searchmodsign(identmod, convtab, nconv);
	if (sign == NULL) {
		ERR("The signature of the module <%s> can't be found.", identstr(identmod));
		return 0;
	}

	SSign *fun = searchsig(sign->stmts, sign->nstmt, identfun);
	if (fun == NULL) {
		ERR("The function <%s> isn't declared in the signature <%s>.", identstr(identfun), identstr(sign->ident));
		return 0;
	}

	if (outsign != NULL) {
		*outsign = sign;
	}
	return fun;
}

static SSign*
searchimplcall(AnalyzeCtx *ctx, intptr identfun, intptr identmod, intptr *convtab, int *nconv, SModSign **outsign)
{
	assert(ctx->impl->kind == SMODIMPL);

	// search among the module params of the impl.
	intptr modules = ctx->impl->modules;
	if (modules == PTRNIL) {
		ERR("Calling a function from the module <%s> which is not declared in the impl <%s>.", identstr(identmod), identstr(ctx->impl->ident));
		return 0;
	}

	SSignatures *s = (SSignatures*) ftptr(&ftast, modules);
	SSignature *signs = (SSignature*) ftptr(&ftast, s->signs);
	intptr isign = PTRNIL;
	for (int i = 0; i < s->nsign; i++) {
		if (signs[i].ident == identmod) {
			isign = signs[i].signature;
			break;
		}
	}

	if (isign == PTRNIL) {
		ERR("Calling a function from the signatures <%s> which is not declared in the impl <%s>.", identstr(identmod), identstr(ctx->impl->ident));
		return 0;
	}

	SModSign *sign = searchmodsign(isign, convtab, nconv);
	if (sign == NULL) {
		ERR("Can't find the signature of the module <%s>.", identstr(isign));
		return 0;
	}

	SSign *fun = searchsig(sign->stmts, sign->nstmt, identfun);
	if (fun == NULL) {
		ERR("The function <%s> isn't declared in the signature <%s>.", identstr(identfun), identstr(sign->ident));
		return 0;
	}

	if (outsign != NULL) {
		*outsign = sign;
	}
	return fun;

}

static Bool
analyzeimplcall(AnalyzeCtx *ctx, ECall *call, Mem *expr, SSign *fun, SModSign *sign, intptr convtab, int nconv, int nsym, intptr *type, int *ptrlvl)
{
	Bool concrete = (ctx == NULL);
	if (!analyzesignreturn(call, expr, fun, sign, convtab, nconv, concrete, type, ptrlvl)) {
		ERR("Error when analyzing the return type of a module function.");
		return 0;
	}

	if (!analyzesignparams(ctx, call->params, call->nparam, expr->addr, fun, sign, convtab, nconv, concrete, nsym)) {
		ERR("Error when analyzing the params of a module function.");
		return 0;
	}

	return 1;
}

static Bool
analyzeskelcall(AnalyzeCtx *ctx, ECall *call, Mem *expr, SSign *fun, SGenerics *skelgen, SGenerics *signgen, int nsym, intptr *type, int *ptrlvl)
{
	if (!analyzeskelreturn(call, expr, fun, skelgen, signgen, type, ptrlvl)) {
		ERR("Error when analyzing the return type of a module function.");
		return 0;
	}

	if (!analyzeskelparams(ctx, call->params, call->nparam, expr->addr, fun, skelgen, signgen, nsym)) {
		ERR("Error when analyzing the params of a module function.");
		return 0;
	}

	return 1;
}

static SSign*
searchskelcall(AnalyzeCtx *ctx, intptr identfun, intptr identmod, SGenerics **skelgen, SGenerics **signgen)
{
	// does the skel has signatures
	intptr signatures = ctx->sign->signatures;
	if (signatures == PTRNIL) {
		ERR("Calling a function from the signatures <%s> which is not declared in the signatures <%s>.", identstr(identmod), identstr(ctx->sign->ident));
		return 0;
	}

	// search in signatures
	SSignatures *s = (SSignatures*) ftptr(&ftast, signatures);
	SSignature *signs = (SSignature*) ftptr(&ftast, s->signs);
	SSignature *sign = NULL;
	for (int i = 0; i < s->nsign; i++) {
		if (signs[i].ident == identmod) {
			sign = signs + i;
			break;
		}
	}

	if (!sign) {
		ERR("Calling a function from the signatures <%s> which is not declared in the signatures <%s>.", identstr(identmod), identstr(ctx->sign->ident));
		return 0;
	}
	*skelgen = (SGenerics*) ftptr(&ftast, sign->generics);


	// search in toplevel signature
	Symbol *sym = searchtopdcl_vis(modsym + MODSIGN, sign->signature);
	if (sym == NULL) {
		ERR("The signature <%s> is never declared.", identstr(sign->signature));
		return 0;
	}

	SModSign *signmod = (SModSign*) ftptr(&ftast, sym->stmt);
	assert(signmod->kind == SMODSIGN);
	*signgen = (SGenerics*) ftptr(&ftast, signmod->generics);

	SSign *fun = searchsig(signmod->stmts, signmod->nstmt, identfun);
	if (fun == NULL) {
		ERR("The function <%s> isn't declared in the signature <%s>.", identstr(identfun), identstr(sign->signature));
		return 0;
	}

	return fun;
}

static Bool
analyzemodcall(AnalyzeCtx *ctx, EAccess *a, ECall *call, intptr *type, int *ptrlvl, int nsym)
{
	Mem *expr = (Mem*) ftptr(&ftast, a->expr);
	if (expr->kind != EMEM) {
		ERR("Unexpected expression <%s>, module call can't be chained.", exprstrs[expr->kind]);
		return 0;
	}

	// is an impl or a skel
	if (ctx != NULL) {
		// is a skel
		if (ctx->impl == NULL) {
			SGenerics *skelgen = NULL;
			SGenerics *signgen = NULL;

			SSign *fun = searchskelcall(ctx, a->ident, expr->addr, &skelgen, &signgen);
			if (fun == NULL) {
				ERR("Function not found in the skeleton.");
				return 0;
			}

			return analyzeskelcall(ctx, call, expr, fun, skelgen, signgen, nsym, type, ptrlvl);
		} else {
			intptr convtab = PTRNIL;
			int nconv = 0;
			SModSign *targetsign = NULL;

			SSign *fun = searchimplcall(ctx, a->ident, expr->addr, &convtab, &nconv, &targetsign);
			if (fun == NULL) {
				ERR("Function not found in the impl.");
				return 0;
			}

			return analyzeimplcall(ctx, call, expr, fun, targetsign, convtab, nconv, nsym, type, ptrlvl);
		}
	}

	intptr convtab = PTRNIL;
	int nconv = 0;
	SModSign *targetsign = NULL;

	SFun *fun = searchtopcall(a->ident, expr->addr, &convtab, &nconv, &targetsign);
	if (fun == NULL) {
		ERR("Function not found in the modules.");
		return 0;
	}

	return analyzeimplcall(ctx, call, expr, fun, targetsign, convtab, nconv, nsym, type, ptrlvl);
}


static Bool
analyzestmtmodcall(AnalyzeCtx *ctx, SAccessMod *a, int nsym)
{
	(void) ctx;
	SCall *call = (SCall*) ftptr(&ftast, a->stmt);
	if (call->kind != SCALL) {
		ERR("Unexpected statement <%s>, statement module call can only be followed by a statement function call.", exprstrs[call->kind]);
		return 0;
	}

	// is an impl or a skel
	if (ctx != NULL) {
		// is a skel
		if (ctx->impl == NULL) {
			SGenerics *skelgen = NULL;
			SGenerics *signgen = NULL;

			SSign *fun = searchskelcall(ctx, call->ident, a->mod, &skelgen, &signgen);
			if (fun == NULL) {
				ERR("Function not found in the skeleton.");
				return 0;
			}
			return analyzeskelparams(ctx, call->params, call->nparam, a->mod, fun, skelgen, signgen, nsym);
		} else {
			intptr convtab = PTRNIL;
			int nconv = 0;
			SModSign *targetsign = NULL;

			SSign *fun = searchimplcall(ctx, call->ident, a->mod, &convtab, &nconv, &targetsign);
			if (fun == NULL) {
				ERR("Function not found in the impl.");
				return 0;
			}
			return analyzesignparams(ctx, call->params, call->nparam, a->mod, fun, targetsign, convtab, nconv, 0, nsym);
		}
	}

	intptr convtab = PTRNIL;
	int nconv = 0;
	SModSign *targetsign = NULL;

	SFun *fun = searchtopcall(call->ident, a->mod, &convtab, &nconv, &targetsign);
	if (fun == NULL) {
		ERR("Function not found in the modules.");
		return 0;
	}

	return analyzesignparams(ctx, call->params, call->nparam, a->mod, fun, targetsign, convtab, nconv, 1, nsym);
}

static SSign*
searchsignfun(SModSign *sign, intptr ident)
{
	if (sign == NULL) {
		return NULL;
	}
	intptr *stmts = (intptr*) ftptr(&ftast, sign->stmts);
	for (int i = 0; i < sign->nstmt; i++) {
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

// Analyze a call to a function of the current module's signature. Module
// bodies can call their own functions directly (including recursively).
static Bool
analyzesignaturecall(AnalyzeCtx *ctx, SSign *fun, intptr callparams, int ncallparam, intptr ident, intptr *type, int *ptrlvl, int nsym)
{
	intptr convtab = PTRNIL;
	int nconv = 0;
	Bool isimpl = (ctx != NULL && ctx->impl != NULL);
	if (isimpl) {
		convtab = ctx->impl->convtab;
		nconv = ctx->impl->nconv;
	}

	intptr realtype = fun->type;
	if (isimpl) {
		getrealtype(fun->type, convtab, nconv, realtype);
	}
	if (type != NULL) {
		*type = realtype;
	}
	if (ptrlvl != NULL) {
		*ptrlvl = fun->ptrlvl;
	}

	if (fun->nparam != ncallparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", ncallparam, identstr(ident), fun->nparam);
		return 0;
	}

	intptr *exprs = (intptr*) ftptr(&ftast, callparams);
	SMember *params = (SMember*) ftptr(&ftast, fun->params);
	for (int i = 0; i < ncallparam; i++) {
		intptr want = params[i].type;
		if (isimpl) {
			getrealtype(params[i].type, convtab, nconv, want);
		}

		intptr got = PTRNIL;
		int gotptrlvl = 0;
		if (!analyzefunexpr(ctx, exprs[i], &got, &gotptrlvl, want, nsym)) {
			ERR("Error when parsing the expression in a module call expression.");
			return 0;
		}

		if (got != want || gotptrlvl != params[i].ptrlvl) {
			ERR("The expression type used as the param <%s> of the function <%s> doesn't match.",
			    identstr(params[i].ident), identstr(ident));
			ERR("Found <%s ptrlvl(%d)> but expects <%s ptrlvl(%d)>.",
			    identstr(got), gotptrlvl, identstr(want), params[i].ptrlvl);
			return 0;
		}
	}
	return 1;
}

static Bool
analyzecall(AnalyzeCtx *ctx, ECall *call, intptr *type, int *ptrlvl, int nsym)
{
	Mem* expr = (Mem*) ftptr(&ftast, call->expr);

	if (expr->kind == EACCESS) {
		EAccess *a = (EAccess*) expr;
		return analyzemodcall(ctx, a, call, type, ptrlvl, nsym);
	}

	if (expr->kind != EMEM) {
		ERR("Unexpected expression <%s> in a call expression.", exprstrs[expr->kind]);
		return 0;
	}

	if (ctx != NULL && ctx->sign != NULL) {
		SSign *own = searchsignfun(ctx->sign, expr->addr);
		if (own != NULL) {
			if (!analyzesignaturecall(ctx, own, call->params, call->nparam, expr->addr, type, ptrlvl, nsym)) {
				return 0;
			}
			call->type = *type;
			call->ptrlvl = *ptrlvl;
			return 1;
		}
	}

	Symbol *sym = searchtopdcl_vis(&signatures, expr->addr);
	if (sym == NULL) {
		if (report_private_if_known(expr->addr)) {
			return 0;
		}
		ERR("The function <%s> is called but never declared.", identstr(expr->addr));
		return 0;
	}
	SFun *stmt = (SFun*) ftptr(&ftast, sym->stmt);
	assert(stmt->kind == SFUN || stmt->kind == SSIGN);

	call->type = stmt->type;
	call->ptrlvl = stmt->ptrlvl;

	*type = stmt->type;
	*ptrlvl = stmt->ptrlvl;

	if (stmt->nparam != call->nparam) {
		ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", call->nparam, identstr(expr->addr), stmt->nparam);
		return 0;
	}

	intptr *exprs = (intptr*) ftptr(&ftast, call->params);
	SMember *params = (SMember*) ftptr(&ftast, stmt->params);
	for (int i = 0; i < call->nparam; i++) {
		intptr type;
		int ptrlvl;
		if (!analyzefunexpr(ctx, exprs[i], &type, &ptrlvl, params[i].type, nsym)) {
			ERR("Error when parsing the expression in a fun call expression.");
			return 0;
		}

		if (type != params[i].type || ptrlvl != params[i].ptrlvl) {
			ERR("The param type <%s of <%s> doesn't match with the signature.", identstr(params[i].ident), identstr(expr->addr));
			return 0;
		}
	}
	INFO("OK for ECALL");
	return 1;
}

static Bool
analyzeaccess(AnalyzeCtx *ctx, EAccess *ac, intptr *type, int *ptrlvl, int nsym)
{
	INFO("analyzeaccess");
	Bool res = 0;

	intptr structtype = PTRNIL;
	int structptrlvl = 0;

	UnknownExpr *base = (UnknownExpr*) ftptr(&ftast, ac->expr);
	if (*base == EMEM) {
		Mem *mem = (Mem*) base;
		SEnum *en = searchenumtype(mem->addr);
		if (en != NULL) {
			SEnumMember *members = (SEnumMember*) ftptr(&ftast, en->members);
			for (int i = 0; i < en->nmember; i++) {
				if (members[i].ident == ac->ident) {
					ac->enumconst = 1;
					ac->type = en->ident;
					ac->ptrlvl = 0;
					*type = ac->type;
					*ptrlvl = 0;
					return 1;
				}
			}
			ERR("The enum <%s> has no member <%s>.", identstr(en->ident), identstr(ac->ident));
			return 0;
		}
	}

	res = analyzefunexpr(ctx, ac->expr, &structtype, &structptrlvl, PTRNIL, nsym);
	if (res == 0) {
		ERR("Error when analyzefunexpr.");
		return 0;
	}

	if (islangtype(structtype)) {
		ERR("There is no field in the langtype.");
		return 0;
	}

	if (structptrlvl != 0) {
		ERR("Accessing of the field of a struct pointer is forbidden. Derefence it before.");
		return 0;
	}

	InstTypeInfo *it = find_insttype(structtype);
	if (it != NULL) {
		SStruct *st = searchgenstruct(it->sign, it->struct_ident);
		if (st == NULL) {
			ERR("The instantiated struct <%s> is not defined in signature <%s>.", identstr(it->struct_ident), identstr(it->sign->ident));
			return 0;
		}
		SMember *sm = searchmember(st->members, st->nmember, ac->ident);
		if (sm == NULL) {
			ERR("Access to a field that doesn't exist <%s.%s>.", identstr(st->ident), identstr(ac->ident));
			return 0;
		}
		resolve_inst_member(it, sm->type, sm->ptrlvl, &ac->type, &ac->ptrlvl);
		*type = ac->type;
		*ptrlvl = ac->ptrlvl;
		return 1;
	}

	Symbol *s = searchstruct(ctx, structtype);
	if (s == NULL) {
		return 0;
	}

	SStruct* st = (SStruct*) ftptr(&ftast, s->stmt);
	assert(st != NULL);

	SMember *sm = searchmember(st->members, st->nmember, ac->ident);
	if (sm == NULL) {
		ERR("Access to a field that doesn't exist <%s.%s>.", identstr(st->ident), identstr(ac->ident));
		return 0;
	}

	intptr realtype = sm->type;
	if (ctx != NULL && ctx->sign != NULL && searchgenstruct(ctx->sign, structtype) == NULL) {
		SModSign *psign = NULL;
		SSignature *pp = NULL;
		if (find_param_struct(ctx, structtype, &psign, &pp) != NULL
		    && isgeneric(realtype) && pp != NULL && pp->generics != PTRNIL
		    && psign != NULL && psign->generics != PTRNIL) {
			SGenerics *pg = (SGenerics*) ftptr(&ftast, psign->generics);
			SGenerics *pga = (SGenerics*) ftptr(&ftast, pp->generics);
			intptr *pgen = (intptr*) ftptr(&ftast, pg->generics);
			intptr *pagen = (intptr*) ftptr(&ftast, pga->generics);
			for (int j = 0; j < pg->ngen; j++) {
				if (pgen[j] == realtype && j < pga->ngen) {
					realtype = pagen[j];
					break;
				}
			}
		}
	}
	if (ctx != NULL && ctx->impl != NULL) {
		getrealtype(realtype, ctx->impl->convtab, ctx->impl->nconv, realtype);
		assert(realtype > 0);
	}

	ac->type = realtype;
	ac->ptrlvl = sm->ptrlvl;
	*type = ac->type;
	*ptrlvl = ac->ptrlvl;

	return 1;
}

static Bool
analyzefunexpr(AnalyzeCtx *ctx, intptr expr, intptr *type, int *ptrlvl, intptr typeinfo, int nsym)
{
	int res = 0;
	UnknownExpr *unknown = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*unknown) {
	case ECSTI:
		*type = langtype2ident[I32];
		if (typeinfo > 0) {
			if (!islangtype(typeinfo)) {
				if (isenumtype(typeinfo)) {
					ERR("Cannot implicitly convert an integer literal to enum <%s>; use an explicit cast.", identstr(typeinfo));
					return 0;
				}
				ERR("The type <%s> provided by the user can't match the expression type: <%s>.", identstr(typeinfo), exprstrs[*unknown]);
				return 0;
			}
			if (typeinfo == langtype2ident[BOOL]) {
				ERR("The type <%s> provided by the user can't match the expression type: <%s>.", identstr(typeinfo), exprstrs[*unknown]);
				return 0;
			}
			*type = typeinfo;
		}
		*ptrlvl = 0;
		return 1;
	case ECSTF:
		*type = langtype2ident[F32];
		if (typeinfo > 0) {
			if (typeinfo != langtype2ident[F32] && typeinfo != langtype2ident[F64]) {
				ERR("The type <%s> provided by the user can't match the expression type: <%s>.", identstr(typeinfo), exprstrs[*unknown]);
				return 0;
			}
			*type = typeinfo;
		}
		*ptrlvl = 0;
		return 1;
	case ECSTS:
		*type = langtype2ident[U8];
		*ptrlvl = 1;
		return 1;
	case ETRUE:
	case EFALSE:
		*type = langtype2ident[BOOL];
		*ptrlvl = 0;
		return 1;
	case EBINOP: {
		EBinop *binop = (EBinop*) unknown;
		res = analyzebinop(ctx, binop, type, ptrlvl, typeinfo, nsym);
		binop->ptrlvl = *ptrlvl;
		binop->type = *type;
		return res;
	}
	case EUNOP: {
		EUnop *unop = (EUnop*) unknown;
		res = analyzeunop(ctx, unop, type, ptrlvl, typeinfo, nsym);
		unop->ptrlvl = *ptrlvl;
		unop->type = *type;
		return res;
	}
	case ESTRUCT: {
		EStruct* st = (EStruct*) unknown;
		*ptrlvl = 0;
		return analyzestruct(ctx, st, type, nsym);
	}
	case ECALL: {
		ECall *call = (ECall*) unknown;
		res = analyzecall(ctx, call, type, ptrlvl, nsym);
		if (!res) {
			return 0;
		}
		if (*type == PTRNIL) {
			ERR("A function that returns nothing can't be used as a value.");
			return 0;
		}
		return 1;
	}
	case EMEM: {
		Mem *mem = (Mem*) unknown;
		SymInfo *sym = searchsyminfo(nsym, mem->addr);

		if (sym == NULL) {
			if (!report_private_if_known(mem->addr)) {
				ERR("Use of the identifier <%s> which has never been declared.", identstr(mem->addr));
			}
			return 0;
		}

		mem->type = sym->type;
		mem->ptrlvl = sym->ptrlvl;
		*type = sym->type;
		*ptrlvl = sym->ptrlvl;
		return 1;
	}
	case EACCESS: {
		EAccess *ac = (EAccess*) unknown;
		return analyzeaccess(ctx, ac, type, ptrlvl, nsym);
	}
	case ECAST: {
		ECast *c = (ECast*) unknown;

		intptr ctype = PTRNIL;
		int cptrlvl = 0;
		if (!analyzefunexpr(ctx, c->expr, &ctype, &cptrlvl, PTRNIL, nsym)) {
			ERR("Error when analyzing the expression of an <%s>.", exprstrs[*unknown]);
			return 0;
		}

		Bool srcscalar = islangtype(ctype) || isenumtype(ctype);
		Bool dstscalar = islangtype(c->type) || isenumtype(c->type);

		if (!srcscalar && cptrlvl < 1) {
			ERR("Impossible to cast a non scalare type <%s>.", identstr(ctype));
			return 0;
		}

		if (!dstscalar && c->ptrlvl < 1) {
			ERR("Impossible to cast <%s> to a non scalare type <%s>.", identstr(ctype), identstr(c->type));
			return 0;
		}

		if (!islangtype(c->type) && !isgeneric(c->type)
		    && !istypedefined(c->type)
		    && searchtopdcl(&genstructsym, c->type) == NULL) {
			ERR("Cannot cast to an undefined type <%s>.", identstr(c->type));
			return 0;
		}

		// if ((cptrlvl < 1 || c->ptrlvl < 1) && cptrlvl != c->ptrlvl) {
		// 	ERR("Impossible to cast a <%s: ptrlvl(%d)> into <%s: ptrlvl(%d)>.", identstr(ctype), cptrlvl, identstr(c->type), c->ptrlvl);
		// 	return 0;
		// }

		*type = c->type;
		*ptrlvl = c->ptrlvl;
		return 1;
	}
	case ESUBSCR: {
		ESubscr *s = (ESubscr*) unknown;	

		intptr typeexpr = -1;
		int ptrlvlexpr = 0;
		if (!analyzefunexpr(ctx, s->expr, &typeexpr, &ptrlvlexpr, -1, nsym)) {
			ERR("Error when analyzefunexpr on a <ESUBSCR>.");
			return 0;
		}

		if (ptrlvlexpr < 1) {
			ERR("Can't subscribe a non pointer.");
			return 0;
		}

		intptr typeidx = -1;
		int ptrlvlidx = 0;
		if (!analyzefunexpr(ctx, s->idxexpr, &typeidx, &ptrlvlidx, -1, nsym)) {
			ERR("Error when analyzefunexpr on a <ESUBSCR>.");
			return 0;
		}

		if (ptrlvlidx != 0) {
			ERR("Can't subscribe with a pointer.");
			return 0;
		}

		if (!islangtype(typeidx)) {
			ERR("Can't subscribe with a structure <%s>.", identstr(typeidx));
			return 0;
		}

		int ltype = ident2langtype[typeidx - typeoffset];
		if (ltype < U8 || ltype > I128) {
			ERR("Can't subscribe an array with the type <%s>.", identstr(typeidx));
			return 0;
		}

		s->type = typeexpr;
		*type = typeexpr;
		s->ptrlvl = ptrlvlexpr - 1;
		*ptrlvl = ptrlvlexpr - 1;
		return 1;
	}

	default:
		ERR("Unexpected statement <%s> in a toplevel declaration.", exprstrs[*unknown]);
		return 0;
	}
	ERR("programming error: Unreachable.");
	return 0;
}

static Bool
analyzefunstmt(AnalyzeCtx *ctx, const SFun *fun, int *nsym, int block, intptr stmt)
{
	UnknownStmt *unknown = (UnknownStmt*) ftptr(&ftast, stmt);
	switch (*unknown) {
	case SNOP:
		return 1;
	case SSEQ: {
		INFO("SSEQ");

		SSeq* seq = (SSeq*) unknown;

		if (!analyzefunstmt(ctx, fun, nsym, block, seq->stmt)) {
			ERR("Error when analyzing a seq in a function.");
			return 0;
		}

		if (!analyzefunstmt(ctx, fun, nsym, block, seq->nxt)) {
			ERR("Error when analyzing a seq in a function.");
			return 0;
		}

		return 1;
	}
	case SDECL: {
		INFO("SDECL");

		intptr type;
		int ptrlvl;

		SDecl *decl = (SDecl*)unknown;
		if (!analyzefunexpr(ctx, decl->expr, &type, &ptrlvl, decl->type, *nsym)) {
			ERR("Error when analyzing a declaration in a function.");
			return 0;
		}

		if ((decl->type > 0) && (decl->type != type || decl->ptrlvl != ptrlvl)) {
			if (isenumtype(decl->type) || isenumtype(type)) {
				ERR("Cannot implicitly convert <%s> to <%s>; use an explicit cast.", identstr(type), identstr(decl->type));
			} else {
				ERR("Incompatible type annotation with the infered type.");
			}
			return 0;
		}

		decl->type = type;
		decl->ptrlvl = ptrlvl;

		if (!insertsyminfo(*nsym, block, decl)) {
			ERR("Error when adding a declaration in a function.");
			return 0;
		}
		*nsym += 1;

		return 1;
	}
	case SIF: {
		INFO("IF");
		intptr type;
		int ptrlvl;

		SIf* _if = (SIf*)unknown;
		if (!analyzefunexpr(ctx, _if->cond, &type, &ptrlvl, PTRNIL, *nsym)) {
			ERR("Error when analyzing the condition of a if.");
			return 0;
		}

		if (type != langtype2ident[BOOL] ||  ptrlvl != 0) {
			ERR("Error the if expression must be a bool expression.");
			return 0;
		}

		int newnsym = *nsym;
		if (!analyzefunstmt(ctx, fun, &newnsym, newnsym, _if->ifstmt)) {
			ERR("Error when analyzing the if stmt of a if.");
			return 0;
		}

		newnsym = *nsym;
		if (_if->elsestmt != PTRNIL && !analyzefunstmt(ctx, fun, &newnsym, newnsym, _if->elsestmt)) {
			ERR("Error when analyzing the else stmt of a if.");
			return 0;
		}
		return 1;
	}
	case SRETURN: {
		INFO("SRETURN");
		SReturn *ret = (SReturn*) unknown;
		intptr type = PTRNIL;
		int ptrlvl = PTRNIL;

		if (ret->expr == PTRNIL) {
			if (fun->type != PTRNIL) {
				ERR("The function <%s> must return a value.", identstr(fun->ident));
				return 0;
			}
			return 1;
		}

		if (fun->type == PTRNIL) {
			ERR("The void function <%s> can't return a value.", identstr(fun->ident));
			return 0;
		}

		if (!analyzefunexpr(ctx, ret->expr, &type, &ptrlvl, fun->type, *nsym)) {
			ERR("Error when analyzing the return statement.");
			return 0;
		}

		if (fun->type != type || fun->ptrlvl != ptrlvl) {
			ERR("Error the return expression <%s: ptrlvl %d> isn't the same as the function return type <%s: ptrlvl %d>.", identstr(type), ptrlvl, identstr(fun->type), fun->ptrlvl);
			return 0;
		}
		INFO("OK ret");

		return 1;
	}
	case SFOR: {
		INFO("SFOR");

		intptr type;
		int ptrlvl;

		SFor *f = (SFor*)unknown;

		int newnsym = *nsym;
		int newblock = newnsym;

		if (!analyzefunstmt(ctx, fun, &newnsym, newblock, f->stmt1)) {
			ERR("Error when analyzing the first stmt of a for.");
			return 0;
		}

		if (!analyzefunstmt(ctx, fun, &newnsym, newblock, f->stmt2)) {
			ERR("Error when analyzing the second stmt of a for.");
			return 0;
		}

		UnknownExpr *cond = (UnknownExpr*) ftptr(&ftast, f->expr);
		if (*cond != ENONE) {
			if (!analyzefunexpr(ctx, f->expr, &type, &ptrlvl, PTRNIL, newnsym)) {
				ERR("Error when analyzing the condition of a for.");
				return 0;
			}

			if (type != langtype2ident[BOOL] || ptrlvl != 0) {
				ERR("Error the for expression must be a bool expression.");
				return 0;
			}
		}

		newblock = newnsym;
		g_loopdepth++;
		if (!analyzefunstmt(ctx, fun, &newnsym, newblock, f->forstmt)) {
			g_loopdepth--;
			ERR("Error when analyzing the body stmt of a for.");
			return 0;
		}
		g_loopdepth--;
		return 1;
	}
	case SWHILE: {
		INFO("SWHILE");
		SWhile *w = (SWhile*) unknown;
		intptr type;
		int ptrlvl = 0;
		int newnsym = *nsym;
		int newblock = newnsym;

		if (!analyzefunexpr(ctx, w->cond, &type, &ptrlvl, PTRNIL, newnsym)) {
			ERR("Error when analyzing the condition of a while.");
			return 0;
		}
		if (type != langtype2ident[BOOL] || ptrlvl != 0) {
			ERR("Error the while expression must be a bool expression.");
			return 0;
		}

		g_loopdepth++;
		if (!analyzefunstmt(ctx, fun, &newnsym, newblock, w->stmt)) {
			g_loopdepth--;
			ERR("Error when analyzing the body stmt of a while.");
			return 0;
		}
		g_loopdepth--;
		return 1;
	}
	case SBREAK:
		if (g_loopdepth <= 0) {
			ERR("break used outside of a loop.");
			return 0;
		}
		return 1;
	case SCONTINUE:
		if (g_loopdepth <= 0) {
			ERR("continue used outside of a loop.");
			return 0;
		}
		return 1;
	case SEXPR: {
		SExpr *e = (SExpr*) unknown;
		intptr type;
		int ptrlvl;
		if (!analyzefunexpr(ctx, e->expr, &type, &ptrlvl, PTRNIL, *nsym)) {
			ERR("Error when analyzing an expression statement.");
			return 0;
		}
		return 1;
	}
	case SCALL: {
		INFO("SCALL");

		SCall *call = (SCall*) unknown;

		if (ctx != NULL && ctx->sign != NULL) {
			SSign *own = searchsignfun(ctx->sign, call->ident);
			if (own != NULL) {
				return analyzesignaturecall(ctx, own, call->params, call->nparam, call->ident, NULL, NULL, *nsym);
			}
		}

		Symbol *sym = searchtopdcl_vis(&signatures, call->ident);
		if (sym == NULL) {
			if (report_private_if_known(call->ident)) {
				return 0;
			}
			ERR("The function <%s> is called but never declared.", identstr(call->ident));
			return 0;
		}
		SFun *stmt = (SFun*) ftptr(&ftast, sym->stmt);
		assert(stmt->kind == SFUN || stmt->kind == SSIGN);

		if (stmt->nparam != call->nparam) {
			ERR("The number of param (%d) in the function call of <%s> doesn't match with the signature (%d).", call->nparam, identstr(call->ident), stmt->nparam);
			return 0;
		}

		intptr *exprs = (intptr*) ftptr(&ftast, call->params);
		SMember *params = (SMember*) ftptr(&ftast, stmt->params);
		for (int i = 0; i < call->nparam; i++) {
			intptr type;
			int ptrlvl;
			if (!analyzefunexpr(ctx, exprs[i], &type, &ptrlvl, params[i].type, *nsym)) {
				ERR("Error when parsing the expression in a fun call expression.");
				return 0;
			}

			if (type != params[i].type || ptrlvl != params[i].ptrlvl) {
				ERR("The param type <%s of <%s> doesn't match with the signature.", identstr(params[i].ident), identstr(call->ident));
				return 0;
			}
		}
		return 1;
	}
	case SACCESSMOD: {
		SAccessMod *a = (SAccessMod*) unknown;
		INFO("SACCESSMOD");
		return analyzestmtmodcall(ctx, a, *nsym);
	}
	case SASSIGN: {
		INFO("SASSIGN");
		SAssign *a = (SAssign*) unknown;

		SymInfo *sym = searchsyminfo(*nsym, a->ident);
		if (sym == NULL) {
			if (!report_private_if_known(a->ident)) {
				ERR("Use of the identifier <%s> which has never been declared.", identstr(a->ident));
			}
			return 0;
		}

		if (sym->cst) {
			ERR("Trying to change the value of the <%s> constant.", identstr(sym->ident));
			return 0;
		}

		intptr type = PTRNIL;
		int ptrlvl = PTRNIL;
		if (!analyzefunexpr(ctx, a->expr, &type, &ptrlvl, sym->type, *nsym)) {
			ERR("Error when parsing the expression in an assign.");
			return 0;
		}

		if (type != sym->type || ptrlvl != sym->ptrlvl) {
			ERR("Assign in the var <%s> of the type <%s : ptrlvl(%d)> an expression of the type <%s : ptrlvl(%d)>.", identstr(a->ident), identstr(sym->type), sym->ptrlvl, identstr(type), ptrlvl);
			return 0;
		}

		return 1;
	}
	case SEXPRASSIGN: {
		INFO("SEXPRASSIGN");
		SExprAssign *a = (SExprAssign*) unknown;

		UnknownExpr *left = (UnknownExpr*) ftptr(&ftast, a->left);
		if (!islvalue_expr(a->left)) {
			ERR("Unexpected expression <%s> at the left expression of an assign.", exprstrs[*left]);
			return 0;
		}
		if (!checkmutable(left, *nsym)) {
			return 0;
		}

		intptr ltype = PTRNIL;
		int lptrlvl = PTRNIL;
		if (!analyzefunexpr(ctx, a->left, &ltype, &lptrlvl, PTRNIL, *nsym)) {
			ERR("Error when parsing the expression in an assign.");
			return 0;
		}

		intptr rtype = PTRNIL;
		int rptrlvl = PTRNIL;
		if (!analyzefunexpr(ctx, a->right, &rtype, &rptrlvl, ltype, *nsym)) {
			ERR("Error when parsing the expression in an assign.");
			return 0;
		}

		if (ltype != rtype || lptrlvl != rptrlvl) {
			ERR("Assign: left is <%s : ptrlvl(%d)> and right <%s : ptrlvl(%d)>.", identstr(ltype), lptrlvl, identstr(rtype), rptrlvl);
			return 0;
		}

		return 1;
	}
	case SBLOCK: {
		INFO("SBLOCK");
		SBlock *block = (SBlock*) unknown;
		int newnsym = *nsym;
		int newblock = newnsym;
		if (!analyzefunstmt(ctx, fun, &newnsym, newblock, block->stmt)) {
			ERR("Error when analyzing a nested block.");
			return 0;
		}
		return 1;
	}
	default:
		ERR("Unexpected <%s> Statement in a function.", stmtstrs[*unknown]);
		return 0;
	}
	return 0;
}


static Bool
inserttopdcl(Symbols *syms, intptr ident, intptr stmt)
{
	Symbol *sym = (Symbol*) ftptr(&ftsym, syms->array);
	for (int i = 0; i < syms->nsym; i++) {
		if (ident == sym[i].ident) {
			return 0;
		}
	}
	sym[syms->nsym] = (Symbol) {
		.ident = ident, .stmt = stmt
	};
	syms->nsym++;

	return 1;
}

Bool
analyzefun(AnalyzeCtx *ctx, SFun *fun, intptr stmt, int nsym)
{
	// Verify the params
	SMember *member = (SMember*) ftptr(&ftast, fun->params);
	if (!checkdup_members(member, fun->nparam)) {
		return 0;
	}
	for (int i = 0; i < fun->nparam; i++) {
		if (!istypedefined(member->type)) {
			ERR("Param %d: <%s> used in the function <%s> but never declared", i, (char*) ftptr(&ftident, member->type), (char*) ftptr(&ftident, fun->ident));
			return 0;
		}
		syminfo[nsym].type = member->type;
		syminfo[nsym].ptrlvl = member->ptrlvl;
		syminfo[nsym].ident = member->ident;
		syminfo[nsym].cst = 0;
		syminfo[nsym].constinit = 0;
		syminfo[nsym].file = ana_curfile;
		syminfo[nsym].pub = 0;
		nsym++;
		member++;
	}

	if (fun->type >= 0 && !istypedefined(fun->type)) {
		ERR("Return type <%s> used in the function <%s> but never declared", (char*) ftptr(&ftident, fun->type), (char*) ftptr(&ftident, fun->ident));
		return 0;
	}

	switch (fun->kind) {
	case SSIGN:
		return 1;
	case SFUN:
		assert(inserttopdcl(&funsym, fun->ident, stmt) == 1);
		break;
	default:
		assert(0 && "Unreachable case");
		return 0;
	}

	int newnsym = nsym;
	g_loopdepth = 0;
	if (!analyzefunstmt(ctx, fun, &newnsym, newnsym, fun->stmt)) {
		ERR("Error when analyzing the fun statements");
		return 0;
	}

	return 1;
}

Symbol*
searchmod(intptr ident, EModSym mod)
{
	return searchtopdcl_vis(modsym + mod, ident);
}

static Bool
issignatureequivalent(SSignature *s, SModSign *sign)
{
	if (s->generics == PTRNIL) {
		return sign->generics == PTRNIL;
	}
	if (sign->generics == PTRNIL) {
		return 0;
	}

	SGenerics *g1 = (SGenerics*) ftptr(&ftast, s->generics);
	SGenerics *g2 = (SGenerics*) ftptr(&ftast, sign->generics);

	return g1->ngen == g2->ngen;
}

static Bool
existgenerics(SGenerics *g, intptr ident)
{
	if (g == NULL) {
		return 0;
	}

	intptr *gens = (intptr*) ftptr(&ftast, g->generics);
	for (int i = 0; i < g->ngen; i++) {
		if (gens[i] == ident) {
			return 1;
		}
	}
	return 0;
}

static Bool
signature_args_defined(SGenerics *g1, SGenerics *g2)
{
	intptr *gens = (intptr*) ftptr(&ftast, g2->generics);
	for (int i = 0; i < g2->ngen; i++) {
		if (isgeneric(gens[i])) {
			if (!existgenerics(g1, gens[i])) {
				ERR("The generic <%s> is not provided by the enclosing signature.", identstr(gens[i]));
				return 0;
			}
		} else if (!istypedefined(gens[i]) && searchtopdcl(&genstructsym, gens[i]) == NULL) {
			report_private_if_known(gens[i]);
			ERR("The type <%s> used as a signature argument is undefined.", identstr(gens[i]));
			return 0;
		}
	}
	return 1;
}

static Bool
sign_is_generic_defined(SGenerics *g1, SSignature *s)
{
	Symbol *sym = searchmod(s->signature, MODSIGN);
	// Verify if a signature is defined.
	if (sym == NULL) {
		ERR("The signature %s is used but it has never been defined.", identstr(s->signature));
		return 0;
	}

	// Verify if the existing signature is equivalent with the used one.
	SModSign *sign = (SModSign*) ftptr(&ftast, sym->stmt);
	assert(sign->kind == SMODSIGN);

	if (!issignatureequivalent(s, sign)) {
		ERR("The signature %s is used isn't compatible with the defined one.", identstr(s->signature));
		return 0;
	}

	// Verify if the generics of the signatures are declared.
	if (s->generics != PTRNIL) {
		SGenerics *g2 = (SGenerics*) ftptr(&ftast, s->generics);
		if (!signature_args_defined(g1, g2)) {
			ERR("The signature %s use a non defined generic.", identstr(s->signature));
			return 0;
		}
	}

	return 1;
}

static Bool
sign_are_generics_defined(intptr generics, intptr signatures)
{
	// No generics
	SGenerics *g = NULL;
	if (generics != PTRNIL) {
		g = (SGenerics*) ftptr(&ftast, generics);

		// Verify generic names
		intptr *genident = (intptr*) ftptr(&ftast, g->generics);
		for (int i = 0; i < g->ngen; i++) {
			if (!isgeneric(genident[i])) {
				ERR("Invalid generic identifier <%s>, it must be a one upper letter.", identstr(genident[i]));
				return 0;
			}
		}
	}

	// No signatures
	if (signatures == PTRNIL) {
		return 1;
	}

	// Generics and signatures
	SSignatures *s = (SSignatures*) ftptr(&ftast, signatures);
	SSignature *signs = (SSignature*) ftptr(&ftast, s->signs);
	for (int i = 0; i < s->nsign; i++) {
		for (int j = 0; j < i; j++) {
			if (signs[i].ident == signs[j].ident) {
				ERR("Duplicate module parameter <%s>.", identstr(signs[i].ident));
				return 0;
			}
		}
		char modfield[256];
		snprintf(modfield, sizeof(modfield), "%s_Modules", identstr(signs[i].ident));
		for (int j = 0; j < s->nsign; j++) {
			if (j != i && strcmp(identstr(signs[j].ident), modfield) == 0) {
				ERR("Module parameter <%s> collides with the generated bundle field for <%s>.",
				    identstr(signs[j].ident), identstr(signs[i].ident));
				return 0;
			}
		}
		if (!sign_is_generic_defined(g, signs + i)) {
			ERR("Usage of a undefined signature in the definition of a signature.");
			return 0;
		}
	}

	return 1;
}

static Bool
sign_is_type_exist(SModSign *s, SGenerics *g, intptr ident, int ptrlvl, Bool verifyptrlvl)
{
	(void)ptrlvl;
	(void)verifyptrlvl;
	if (istypedefined(ident)) {
		return 1;
	}

	if (existgenerics(g, ident)) {
		return 1;
	}

	if (searchtopdcl(&genstructsym, ident)) {
		if (searchgenstruct(s, ident)) {
			return 1;
		}
	}

	ERR("Verify if the struct is defined in the module.");
	return 0;
}

static Bool
sign_analyze_stmt(SModSign *sign, SGenerics *g, intptr stmt)
{
	UnknownStmt *unknown = (UnknownStmt*) ftptr(&ftast, stmt);
	switch (*unknown) {
	case SSTRUCT: {
		SStruct *s = (SStruct*) unknown;
		// Verify members
		if (s->nmember > 0) {
			SMember *m = (SMember*) ftptr(&ftast, s->members);
			if (!checkdup_members(m, s->nmember)) {
				return 0;
			}
			for (int i = 0; i < s->nmember; i++) {
				if (!sign_is_type_exist(sign, g, m[i].type, m[i].ptrlvl, 1)) {
					ERR("Using of <%s ptrlvl(%d)> which is undefined.", identstr(m[i].type), m[i].ptrlvl);
					ERR("In the struct <%s>.", identstr(s->ident));
					return 0;
				}
			}
		}
		inserttopdcl(&genstructsym, s->ident, stmt);
		break;
	}
	case SSIGN: {
		SSign *s = (SSign*) unknown;
		// Verify return type
		if (s->type != PTRNIL && !sign_is_type_exist(sign, g, s->type, s->ptrlvl, 1)) {
			ERR("Using an undefined type <%s>.", identstr(s->type));
			ERR("In the fun <%s>.", identstr(s->ident));
			return 0;
		}

		// Verify params
		if (s->nparam > 0) {
			SMember *m = (SMember*) ftptr(&ftast, s->params);
			for (int i = 0; i < s->nparam; i++) {
				if (!sign_is_type_exist(sign, g, m[i].type, m[i].ptrlvl, 1)) {
					ERR("Using of <%s ptrlvl(%d)> which is undefined.", identstr(m[i].type), m[i].ptrlvl);
					ERR("In the fun <%s>.", identstr(s->ident));
					return 0;
				}
			}
		}

		break;
	}
	default:
		ERR("Unexpected stmt <%s> in a module signature.", stmtstrs[*unknown]);
		return 0;
	}

	return 1;
}

Bool
analyzemodsign(SModSign *sign)
{
	// Register every data type first so structs can refer to themselves or to
	// a later struct of the same signature through pointers.
	intptr* sstmt = (intptr*) ftptr(&ftast, sign->stmts);
	for (int i = 0; i < sign->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, sstmt[i]);
		if (*u == SSTRUCT) {
			SStruct *s = (SStruct*) u;
			inserttopdcl(&genstructsym, s->ident, sstmt[i]);
		}
	}

	// Verify the generics.
	if (!sign_are_generics_defined(sign->generics, sign->signatures)) {
		ERR("The module signature <%s> isn't correct.", identstr(sign->ident));
		return 0;
	}

	// Verify that there is only SSign or SStruct + analyze.
	intptr* stmt = (intptr*) ftptr(&ftast, sign->stmts);
	for (int i = 0; i < sign->nstmt; i++) {
		SGenerics *g = NULL;
		if (sign->generics != PTRNIL) {
			g = (SGenerics*) ftptr(&ftast, sign->generics);
		}

		if (!sign_analyze_stmt(sign, g, stmt[i])) {
			ERR("The stmts of the module signature <%s> isn't correct.", identstr(sign->ident));
			return 0;
		}
	}
	for (int i = 0; i < sign->nstmt; i++) {
		UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmt[i]);
		if (*u != SSTRUCT) {
			continue;
		}
		SStruct *st = (SStruct*) u;
		intptr path[64];
		path[0] = st->ident;
		if (!byval_cycle_sig(sign, st->ident, path, 1)) {
			return 0;
		}
	}

	return 1;
}

static Bool
getmodinfo(intptr module, intptr *generics, intptr *signature)
{
	Symbol *s = NULL;

	s = searchtopdcl_vis(modsym + MODIMPL, module);
	if (s != NULL) {
		SModImpl *i = (SModImpl*) ftptr(&ftast, s->stmt);
		assert(i->kind == SMODIMPL || i->kind == SDECLMODIMPL);
		*generics = i->generics;
		*signature = i->signature;
		return 1;
	}

	s = searchtopdcl_vis(modsym + MODDEF, module) ;
	if (s != NULL) {
		SModDef *d = (SModDef*) ftptr(&ftast, s->stmt);
		assert(d->kind == SMODDEF);

		Symbol *skel = searchtopdcl_vis(modsym + MODSKEL, d->skeleton);
		if (skel == NULL) {
			ERR("The module <%s> define an undefined skeleton <%s>.", identstr(d->ident), identstr(d->skeleton));
			return 0;
		}
		SModSkel *sk = (SModSkel*) ftptr(&ftast, skel->stmt);
		assert(sk->kind == SMODSKEL || sk->kind == SDECLMODSKEL);

		*generics = d->generics;
		*signature = sk->signature;
		return 1;
	}

	ERR("The module <%s> is undefined.", identstr(module));
	return 0;
}

static Bool
impl_verify_generics(intptr ident, intptr generics, intptr *convtab, int *nconv, SModSign *sign)
{
	SGenerics *g1 = NULL;
	SGenerics *g2 = NULL;

	if (generics != PTRNIL) {
		g1 = (SGenerics*) ftptr(&ftast, generics);
	}

	if (sign->generics != PTRNIL) {
		g2 = (SGenerics*) ftptr(&ftast, sign->generics);
	}

	if ((g1 == NULL || g2 == NULL) && g1 != g2) {
		ERR("Incompatible generics of <%s> with its signature <%s>.", identstr(ident), identstr(sign->ident));
		return 0;
	}

	if (g1 != NULL) {
		if (g1->ngen != g2->ngen) {
			ERR("Incompatible generics of <%s> with its signature <%s>.", identstr(ident), identstr(sign->ident));
			return 0;
		}

		// Build the conversion table, gentype -> real type.
		intptr *t1 = (intptr*) ftptr(&ftast, g1->generics);
		intptr *t2 = (intptr*) ftptr(&ftast, g2->generics);

		{
			*convtab = ftalloc(&ftast, sizeof(SConv));
			*nconv = g1->ngen;
			SConv *c = (SConv*) ftptr(&ftast, *convtab);

			for (int i = 0; i < g1->ngen; i++) {
				if (!istypedefined(t1[i])) {
					report_private_if_known(t1[i]);
					ERR("In <%s> the type <%s> is used but never defined.", identstr(ident), identstr(t1[i]));
					return 0;
				}

				// Build conv table.
				c[i].real = t1[i];
				c[i].gen = t2[i];
				(void) ftalloc(&ftast, sizeof(SConv));
			}
		}
	}
	return 1;
}

static Bool
impl_verify_module(intptr ident, intptr modules, intptr convtab, int nconv, SModSign *sign)
{
	SSignatures *s1 = NULL;
	SSignatures *s2 = NULL;

	if (modules != PTRNIL) {
		s1 = (SSignatures*) ftptr(&ftast, modules);
	}

	if (sign->signatures != PTRNIL) {
		s2 = (SSignatures*) ftptr(&ftast, sign->signatures);
	}

	if ((s1 == NULL || s2 == NULL) && s1 != s2) {
		ERR("Incompatible modules of <%s> with its signature <%s>.", identstr(ident), identstr(sign->ident));
		return 0;
	}

	if (s1 != NULL) {
		if (s1->nsign != s2->nsign) {
			ERR("Incompatible modules of <%s> with its signature <%s>.", identstr(ident), identstr(sign->ident));
			return 0;
		}

		SSignature *ss1 = (SSignature*) ftptr(&ftast, s1->signs);
		SSignature *ss2 = (SSignature*) ftptr(&ftast, s2->signs);
		for (int i = 0; i < s1->nsign; i++) {
			if (ss1[i].ident != ss2[i].ident) {
				ERR("The %d module params are incompatible <%s> != <%s>", i, identstr(ss1[i].ident), identstr(ss2[i].ident));
				ERR("Incompatible module params of <%s> with its signature <%s>.", identstr(ident), identstr(sign->ident));
				return 0;
			}

			intptr mgen = PTRNIL;
			intptr msign = PTRNIL;
			// search module...
			if (!getmodinfo(ss1[i].signature, &mgen, &msign)) {
				ERR("Implementing <%s> with the undefined module <%s>.", identstr(ident), identstr(ss1[i].signature));
				return 0;
			}

			// verify module signature
			if (ss2[i].signature != msign) {
				ERR("In <%s> using <%s: %s> as the signature type of <%s> but <%s> is required.", identstr(ident), identstr(ss1[i].ident), identstr(ss1[i].signature), identstr(msign), identstr(ss2[i].signature));
				return 0;
			}

			// verify module generics
			SGenerics *ss2gen = NULL;
			if (ss2[i].generics != PTRNIL) {
				ss2gen = (SGenerics*) ftptr(&ftast, ss2[i].generics);
			}

			SGenerics *mgengen = NULL;
			if (mgen != PTRNIL) {
				mgengen = (SGenerics*) ftptr(&ftast, mgen);
			}

			if ((ss2gen == NULL || mgengen == NULL) && ss2gen != mgengen) {
				ERR("In <%s> using <%s: %s> as the signature type of <%s> but generics can't match signatures", identstr(ident), identstr(ss1[i].ident), identstr(ss1[i].signature), identstr(msign));
				return 0;
			}

			if (ss2gen != NULL) {
				if (ss2gen->ngen != mgengen->ngen) {
					ERR("In <%s> using <%s: %s> as the signature type of <%s> but generics can't match signatures", identstr(ident), identstr(ss1[i].ident), identstr(ss1[i].signature), identstr(msign));
					return 0;
				}

				intptr *t1 = (intptr*) ftptr(&ftast, mgengen->generics);
				intptr *t2 = (intptr*) ftptr(&ftast, ss2gen->generics);
				for (int j = 0; j < ss2gen->ngen; j++) {
					intptr real = t2[j];
					if (isgeneric(real)) {
						real = searchreal(convtab, nconv, real);
					}
					if (real == PTRNIL || real != t1[j]) {
						ERR("In <%s> using <%s: %s> as the signature type of <%s> but generics can't match signatures", identstr(ident), identstr(ss1[i].ident), identstr(ss1[i].signature), identstr(msign));
						return 0;
					}
				}
			}
		}
	}
	return 1;
}

static Bool
impl_verify_funsig(intptr convtab, int nconv, SFun *impl, SSign *sign, int *localnsym)
{
	if (impl->ident != sign->ident) {
		ERR("Expects the functions in the same order in the impl and in the signature.");
		return 0;
	}

	int signtype = PTRNIL;
	getrealtype(sign->type, convtab, nconv, signtype);
	assert((signtype > 0 || signtype == PTRNIL) && "Unreachable assert.");

	if (signtype != impl->type || impl->ptrlvl != sign->ptrlvl) {
		ERR("Incompatible return type in <%s>, signature <%s ptrlvl(%d)> impl <%s ptrlvl(%d)>.",
		    identstr(impl->ident), identstr(sign->type), sign->ptrlvl, identstr(impl->type), impl->ptrlvl);
		return 0;
	}

	if (sign->nparam != impl->nparam) {
		ERR("Incompatible number of param in <%s>.", identstr(impl->ident));
		return 0;
	}

	SMember *m1 = (SMember*) ftptr(&ftast, impl->params);
	SMember *m2 = (SMember*) ftptr(&ftast, sign->params);
	if (!checkdup_members(m1, impl->nparam)) {
		return 0;
	}
	*localnsym = nsym;
	for (int i = 0; i < impl->nparam; i++) {
		if (m1[i].ident != m2[i].ident) {
			ERR("Incompatible param identifier in <%s>, <%s> != <%s>.", identstr(impl->ident), identstr(m1[i].ident), identstr(m2[i].ident));
			return 0;
		}

		int signtype = PTRNIL;
		getrealtype((m2[i].type), convtab, nconv, signtype);
		assert(signtype > 0 && "Unreachable assert.");
		if (signtype != m1[i].type || m1[i].ptrlvl != m2[i].ptrlvl) {
			ERR("Incompatible param type in <%s> of <%s>, signature <%s ptrlvl(%d)> impl <%s ptrlvl(%d)>.",
			    identstr(impl->ident), identstr(m1[i].ident), identstr(m2[i].type), m2[i].ptrlvl, identstr(m1[i].type), m1[i].ptrlvl);
			return 0;
		}
		syminfo[*localnsym].type = m1[i].type;
		syminfo[*localnsym].ptrlvl = m1[i].ptrlvl;
		syminfo[*localnsym].ident = m1[i].ident;
		syminfo[*localnsym].cst = 0;
		syminfo[*localnsym].constinit = 0;
		syminfo[*localnsym].file = ana_curfile;
		syminfo[*localnsym].pub = 0;
		*localnsym += 1;
	}

	return 1;
}

static Bool
impl_verify_stmts(SModImpl *impl, SModSign *sign)
{
	if (impl->nstmt > sign->nstmt) {
		ERR("There is more stmt in the the implementation than in the signature.");
		return 0;
	}

	intptr *stmt1 = (intptr*) ftptr(&ftast, impl->stmts);
	intptr *stmt2 = (intptr*) ftptr(&ftast, sign->stmts);

	int i2 = 0;
	for (int i1 = 0; i1 < impl->nstmt; i1++) {
		SSign *f2 = NULL;
		while (1) {
			if (i2 >= sign->nstmt) {
				ERR("Statements of the impl are incompatible with the statements of the signature.");
				return 0;
			}
			f2 = (SSign*) ftptr(&ftast, stmt2[i2]);
			if (f2->kind == SSIGN) {
				break;
			}
			i2++;
		}

		SFun *f1 = (SFun*) ftptr(&ftast, stmt1[i1]);
		if (f1->kind != SFUN) {
			ERR("Unexpected statement <%s> in an impl.", stmtstrs[f1->kind]);
			return 0;
		}

		int localnsym = 0;
		// Verify function signature
		if (!impl_verify_funsig(impl->convtab, impl->nconv, f1, f2, &localnsym)) {
			ERR("Incompatible functions.");
			return 0;
		}
		i2++;

		AnalyzeCtx ctx = (AnalyzeCtx) {
			.sign = sign,
			.impl = impl,
		};

		// Analyze function stmt
		g_loopdepth = 0;
		if (!analyzefunstmt(&ctx, f1, &localnsym, localnsym, f1->stmt)) {
			ERR("Error when analyzing fun stmt in an implementation.");
			return 0;
		}
	}

	return 1;
}

Bool
analyzemodimpl(SModImpl *impl)
{
	// Search the module signature.
	Symbol *s = searchtopdcl_vis(modsym + MODSIGN, impl->signature);
	if (s == NULL) {
		ERR("Impl of <%s> an undefined signature <%s>", identstr(impl->ident), identstr(impl->signature));
		return 0;
	}
	SModSign *sign = (SModSign*) ftptr(&ftast, s->stmt);
	assert(sign->kind == SMODSIGN && "MODSIGN Table must contain only mod signatures");

	// Verify the generics.
	if (!impl_verify_generics(impl->ident, impl->generics, &impl->convtab, &impl->nconv, sign)) {
		ERR("Error when analyzing <%s>.", identstr(impl->ident));
		return 0;
	}

	// Verify the modules.
	if (!impl_verify_module(impl->ident, impl->modules, impl->convtab, impl->nconv, sign)) {
		ERR("Error when analyzing <%s>.", identstr(impl->ident));
		return 0;
	}

	if (impl->kind == SDECLMODIMPL) {
		return 1;
	}

	// Verify the stmts.
	if (!impl_verify_stmts(impl, sign)) {
		ERR("Error when analyzing <%s>.", identstr(impl->ident));
		return 0;
	}

	return 1;
}

static Bool
skel_verify_sign(SFun *f, SSign *s, int *localnsym)
{
	if (f->ident != s->ident) {
		ERR("Unmatching function name <%s> with its signature <%s>.", identstr(f->ident), identstr(s->ident));
		return 0;
	}

	if (f->type != s->type || f->ptrlvl != s->ptrlvl) {
		ERR("Unmatching return type of the function <%s> with its signature, <%s ptrlvl(%d)> != <%s ptrlvl(%d)>.",
		    identstr(f->ident), identstr(f->type), f->ptrlvl, identstr(s->type), s->ptrlvl);
		return 0;
	}

	if (f->nparam != s->nparam) {
		ERR("Unmatching param number of the function <%s> with its signatured)>.",
		    identstr(f->ident));
		return 0;
	}

	SMember *m1 = (SMember*) ftptr(&ftast, f->params);
	SMember *m2 = (SMember*) ftptr(&ftast, s->params);
	if (!checkdup_members(m1, f->nparam)) {
		return 0;
	}
	for (int i = 0; i < f->nparam; i++) {
		if (m1[i].ident != m2[i].ident || m1[i].type != m2[i].type || m1[i].ptrlvl != m2[i].ptrlvl) {
			ERR("Unmatching param of the function <%s> with its signatured)>, %s : <%s ptrlvl(%d) != %s : <%s ptrlvl(%d)",
			    identstr(f->ident), identstr(m1[i].ident), identstr(m1[i].type), m1[i].ptrlvl, identstr(m2[i].ident), identstr(m2[i].type), m2[i].ptrlvl);
			return 0;
		}
		syminfo[*localnsym].type = m1[i].type;
		syminfo[*localnsym].ptrlvl = m1[i].ptrlvl;
		syminfo[*localnsym].ident = m1[i].ident;
		syminfo[*localnsym].cst = 0;
		syminfo[*localnsym].constinit = 0;
		syminfo[*localnsym].file = ana_curfile;
		syminfo[*localnsym].pub = 0;
		*localnsym += 1;
	}

	return 1;
}

Bool
analyzemodskel(SModSkel *skel)
{
	// Verify the existance of the signature.
	Symbol *s = searchtopdcl_vis(modsym + MODSIGN, skel->signature);
	if (s == NULL) {
		ERR("The skeleton <%s> use an undefined signature <%s>.", identstr(skel->ident), identstr(skel->signature));
		return 0;
	}

	SModSign *sign = (SModSign*) ftptr(&ftast, s->stmt);
	assert(sign->kind == SMODSIGN);

	if (skel->kind == SDECLMODSKEL) {
		return 1;
	}

	if (skel->nstmt > sign->nstmt) {
		ERR("There is more stmt in the skeleton than in the signature.");
		return 0;
	}

	intptr *stmt1 = (intptr*) ftptr(&ftast, skel->stmts);
	intptr *stmt2 = (intptr*) ftptr(&ftast, sign->stmts);

	AnalyzeCtx ctx = (AnalyzeCtx) {
		.sign = sign,
		.impl = NULL,
	};

	int i2 = 0;
	for (int i1 = 0; i1 < skel->nstmt; i1++) {

		SSign *f2 = NULL;
		while (1) {
			if (i2 >= sign->nstmt) {
				ERR("Statements of the skeleton are incompatible with the statements of the signature.");
				return 0;
			}
			f2 = (SSign*) ftptr(&ftast, stmt2[i2]);
			if (f2->kind == SSIGN) {
				break;
			}
			i2++;
		}

		SFun *f1 = (SFun*) ftptr(&ftast, stmt1[i1]);
		if (f1->kind != SFUN) {
			ERR("Unexpected statement <%s> in a skeleton.", stmtstrs[f1->kind]);
			return 0;
		}

		int localnsym = nsym;
		// Verify function signature
		if (!skel_verify_sign(f1, f2, &localnsym)) {
			ERR("Incompatible functions.");
			return 0;
		}

		g_loopdepth = 0;
		if (!analyzefunstmt(&ctx, f1, &localnsym, localnsym, f1->stmt)) {
			ERR("Error when analyzing the function <%s> of the skel <%s>.", identstr(f1->ident), identstr(skel->ident));
			return 0;
		}

		i2++;
	}

	return 1;
}

Bool
analyzemoddef(SModDef *def)
{
	// Verify the existance of the skeleton.
	Symbol *s = searchtopdcl_vis(modsym + MODSKEL, def->skeleton);
	if (s == NULL) {
		ERR("The skeleton <%s> use an undefined signature <%s>.", identstr(def->ident), identstr(def->skeleton));
		return 0;
	}

	SModSkel *skel = (SModSkel*) ftptr(&ftast, s->stmt);
	assert(skel->kind == SMODSKEL || skel->kind == SDECLMODSKEL);

	// Get the skel signature.
	s = searchtopdcl_vis(modsym + MODSIGN, skel->signature);
	assert(s != NULL);
	SModSign *sign = (SModSign*) ftptr(&ftast, s->stmt);
	assert(sign->kind == SMODSIGN);

	if (!impl_verify_generics(def->ident, def->generics, &def->convtab, &def->nconv, sign)) {
		ERR("Error in the definition of the module <%s>.", identstr(def->ident));
		return 0;
	}
	if (!impl_verify_module(def->ident, def->modules, def->convtab, def->nconv, sign)) {
		ERR("Error in the definition of the module <%s>.", identstr(def->ident));
		return 0;
	}

	return 1;
}

Bool
ispub(const StmtArray *pubsym, const intptr ident, const EStmt *kind)
{
	intptr *array = (intptr*) ftptr(&ftsym, pubsym->stmts);
	for (int i = 0; i < pubsym->nstmt; i++) {
		SToplevl *top = (SToplevl*) ftptr(&ftast, array[i]);
		// names match
		if (top->ident == ident) {
			// kind match
			int j = 0;
			while (kind[j] != 0) {
				if (kind[j] == top->kind) {
					return 1;
				}
				j++;
			}
		}
	}

	return 0;
}

Bool
analyzepub(StmtArray *pubsym)
{
	static const EStmt structkind[] = {SSTRUCT, SENUM, SNOP};
	static const EStmt sigkind[] = {SMODSIGN, SNOP};
	static const EStmt implkind[] = {SMODIMPL, SDECLMODIMPL, SMODDEF, SNOP};
	static const EStmt skelkind[] = {SMODSKEL, SDECLMODSKEL, SNOP};

	intptr *array = (intptr*) ftptr(&ftsym, pubsym->stmts);
	for (int i = 0; i < pubsym->nstmt; i++) {
		UnknownStmt *unknown = (UnknownStmt*) ftptr(&ftast, array[i]);
		switch (*unknown) {
		case SSIGN:
		// fallthrough
		case SFUN: {
			SSign *sign = (SSign*) unknown;
			if (sign->type != PTRNIL && !islangtype(sign->type)) {
				if (!ispub(pubsym, sign->type, structkind)) {
					ERR("Error <%s> is public but its return type <%s> is not public.", identstr(sign->ident), identstr(sign->type));
					return 0;
				}
			}
			SMember *m = (SMember*) ftptr(&ftast, sign->params);
			// verify its params are public.
			for (int j = 0; j < sign->nparam; j++) {
				if (!islangtype(m[j].type)) {
					if (!ispub(pubsym, m[j].type, structkind)) {
						ERR("Error <%s> is public but not the type <%s> of the param <%s>.", identstr(sign->ident), identstr(m[j].type), identstr(m[j].ident));
						return 0;
					}
				}
			}
			break;
		}
		case SSTRUCT: {
			SStruct *st = (SStruct*) unknown;
			SMember *m = (SMember*) ftptr(&ftast, st->members);
			// verify its members are public.
			for (int j = 0; j < st->nmember; j++) {
				if (!islangtype(m[j].type)) {
					if (!ispub(pubsym, m[j].type, structkind)) {
						ERR("Error <%s> is public but not the type <%s> of the param <%s>.", identstr(st->ident), identstr(m[j].type), identstr(m[j].ident));
						return 0;
					}
				}
			}
			break;
		}
		case SENUM:
			break;
		case SDECL: {
			SDecl *decl = (SDecl*) unknown;
			if (decl->type != PTRNIL && !islangtype(decl->type)) {
				if (!ispub(pubsym, decl->type, structkind)) {
					ERR("The public declaration <%s> uses the non public type <%s>.",
					    identstr(decl->ident), identstr(decl->type));
					return 0;
				}
			}
			break;
		}
		case SDECLMODIMPL:
		// fallthrough
		case SMODIMPL: {
			SModImpl *i = (SModImpl*) unknown;

			// verify its signature is public.
			if (!ispub(pubsym, i->signature, sigkind)) {
				ERR("The public impl <%s> implement a non public signature <%s>.", identstr(i->ident), identstr(i->signature));
				return 0;
			}

			// verify its types are public.
			if (i->generics != -1) {
				SGenerics *gens = (SGenerics*) ftptr(&ftast, i->generics);
				intptr *types = (intptr*) ftptr(&ftast, gens->generics);
				for (int j = 0; j < gens->ngen; j++) {
					if (!islangtype(types[j])) {
						if (!ispub(pubsym, types[j], structkind)) {
							ERR("The public impl <%s> use a non public struct <%s> as generic param.", identstr(i->ident), identstr(types[j]));
							return 0;
						}
					}
				}
			}

			// verify its modules are public.
			if (i->modules != -1) {
				SSignatures *signs = (SSignatures*) ftptr(&ftast, i->modules);
				SSignature *sign = (SSignature*) ftptr(&ftast, signs->signs);
				for (int j = 0; j < signs->nsign; j++) {
					if (!ispub(pubsym, sign[j].signature, implkind)) {
						ERR("The public impl <%s> use a non public module <%s>.", identstr(i->ident), identstr(sign[j].signature));
						return 0;
					}
				}
			}
			break;
		}
		case SMODDEF: {
			SModDef *def = (SModDef*) unknown;
			// verify its skeleton is public.
			if (!ispub(pubsym, def->skeleton, skelkind)) {
				ERR("The public definition <%s> implement a non public skeleton <%s>.", identstr(def->ident), identstr(def->skeleton));
				return 0;
			}

			// verify its types are public.
			if (def->generics != -1) {
				SGenerics *gens = (SGenerics*) ftptr(&ftast, def->generics);
				intptr *types = (intptr*) ftptr(&ftast, gens->generics);
				for (int j = 0; j < gens->ngen; j++) {
					if (!islangtype(types[j])) {
						if (!ispub(pubsym, types[j], structkind)) {
							ERR("The public impl <%s> use a non public struct <%s> as generic param.", identstr(def->ident), identstr(types[j]));
							return 0;
						}
					}
				}
			}

			// verify its modules are public.
			if (def->modules != -1) {
				SSignatures *signs = (SSignatures*) ftptr(&ftast, def->modules);
				SSignature *sign = (SSignature*) ftptr(&ftast, signs->signs);
				for (int j = 0; j < signs->nsign; j++) {
					if (!ispub(pubsym, sign[j].signature, implkind)) {
						ERR("The public impl <%s> use a non public module <%s>.", identstr(def->ident), identstr(sign[j].signature));
						return 0;
					}
				}
			}
			break;
		}
		case SDECLMODSKEL:
		// fallthrough
		case SMODSKEL: {
			SModSkel *skel = (SModSkel*) unknown;
			// verify its signature is public.
			if (!ispub(pubsym, skel->signature, sigkind)) {
				ERR("The public impl <%s> implement a non public signature <%s>.", identstr(skel->ident), identstr(skel->signature));
				return 0;
			}
			break;
		}
		case SMODSIGN: {
			SModSign *sign = (SModSign*) unknown;
			// verify its signatures are public.
			if (sign->signatures != -1) {
				SSignatures *signs = (SSignatures*) ftptr(&ftast, sign->signatures);
				SSignature *sign = (SSignature*) ftptr(&ftast, signs->signs);
				for (int j = 0; j < signs->nsign; j++) {
					if (!ispub(pubsym, sign[j].signature, sigkind)) {
						ERR("The public signature <%s> uses a non public module signature <%s> for parameter <%s>.",
						    identstr(sign->ident), identstr(sign[j].signature), identstr(sign[j].ident));
						return 0;
					}
				}
			}
			break;
		}
		default: {
			ERR("Unexpected public statement <%s>.", stmtstrs[*unknown]);
			return 0;
		}
		}
	}
	return 1;
}
