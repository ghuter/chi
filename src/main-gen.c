#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

#include "lib/fatarena.h"
#include "lib/map.h"
#include "lib/token.h"
#include "lex.h"
#include "parser.h"
#include "analyzer.h"
#include "gen.h"

#define STRINGIFY(x) #x
#define TOSTRING(x) STRINGIFY(x)

#define TODO(message) \
    do { \
        fprintf(stderr, "TODO(%s): %s\n", TOSTRING(__LINE__), message); \
    } while (0)

#define ERR(...) fprintf(stderr, "ERR(%d,%d): ", __LINE__, line); fprintf(stderr, __VA_ARGS__), fprintf(stderr, "\n")
#define identstr(_ident) ((char*) ftptr(&ftident, _ident))

const Str langtypes[NLANGTYPE] = {
	{(uint8_t*)"bool",   4},
	{(uint8_t*)"u8",     2},
	{(uint8_t*)"u16",    3},
	{(uint8_t*)"u32",    3},
	{(uint8_t*)"u64",    3},
	{(uint8_t*)"u128",   4},
	{(uint8_t*)"i8",     2},
	{(uint8_t*)"i16",    3},
	{(uint8_t*)"i32",    3},
	{(uint8_t*)"i64",    3},
	{(uint8_t*)"i128",   4},
	{(uint8_t*)"f32",    3},
	{(uint8_t*)"f64",    3},
};

int ident2langtype[NLANGTYPE * 4] = {-1};
int langtype2ident[NLANGTYPE]     = {-1};
int typeoffset = -1;
int typeend = -1;

FatArena fttok   = {0};
FatArena ftident = {0};
FatArena ftlit   = {0};
FatArena ftimmed = {0};
FatArena fttmp   = {0};
FatArena ftast   = {0};
FatArena ftsym   = {0};
FatArena ftcode  = {0};

Symbols funsym       = {0};
Symbols identsym     = {0};
Symbols typesym      = {0};
Symbols signatures   = {0};
Symbols genstructsym = {0};

Symbols modsign = {0};
Symbols modskul = {0};
Symbols modimpl = {0};
Symbols moddef  = {0};

Symbols modsym[NMODSYM] = {0};

StmtArray pubsym = {0};
StmtArray imports = {0};

SymInfo *syminfo = NULL;
int nsym = 0;

int fstlangtype = -1;
int lstlangtype = -1;

int line = 0;

#define MAXFILES 64
#define MAXINCLUDE 64
#define MAXPRIVATE 512

typedef struct {
	intptr from;
	intptr to;
} RenameEntry;

typedef struct {
	RenameEntry map[MAXPRIVATE];
	int n;
} FileRename;

static char file_path[MAXFILES][PATH_MAX];
static char file_dir[MAXFILES][PATH_MAX];
static int file_edges[MAXFILES][MAXFILES];
static int file_nedge[MAXFILES];
static int file_imp_begin[MAXFILES];
static int file_imp_end[MAXFILES];
static FileRename file_rename[MAXFILES];
static int nfiles = 0;
static char include_dirs[MAXINCLUDE][PATH_MAX];
static int ninclude_dirs = 0;
static Bool root_is_stdin = 0;

static intptr
rename_ident(FileRename *r, intptr ident)
{
	if (ident == -1) {
		return ident;
	}
	for (int i = r->n - 1; i >= 0; i--) {
		if (r->map[i].from == ident) {
			return r->map[i].to;
		}
	}
	return ident;
}

static intptr
make_mangled_ident(intptr orig, int fid)
{
	char buf[512];
	int n = snprintf(buf, sizeof(buf), "%s__chi_f%d", (char*) ftptr(&ftident, orig), fid);
	if (n < 0 || (size_t)n >= sizeof(buf)) {
		ERR("Identifier too long to mangle: <%s>.", (char*) ftptr(&ftident, orig));
		return orig;
	}
	int addr = ftalloc(&ftident, n + 1);
	if (addr < 0) {
		ERR("Out of memory while mangling an identifier.");
		return orig;
	}
	memcpy(ftptr(&ftident, addr), buf, (size_t)n + 1);
	return addr;
}

static void rename_expr(intptr expr, FileRename *r);
static void rename_stmt(intptr stmt, FileRename *r, Bool inmodule);

static void
rename_generics(intptr generics, FileRename *r)
{
	if (generics == -1) {
		return;
	}
	SGenerics *g = (SGenerics*) ftptr(&ftast, generics);
	intptr *types = (intptr*) ftptr(&ftast, g->generics);
	for (int i = 0; i < g->ngen; i++) {
		types[i] = rename_ident(r, types[i]);
	}
}

static void
rename_signatures(intptr sigs, FileRename *r)
{
	if (sigs == -1) {
		return;
	}
	SSignatures *ss = (SSignatures*) ftptr(&ftast, sigs);
	SSignature *arr = (SSignature*) ftptr(&ftast, ss->signs);
	for (int i = 0; i < ss->nsign; i++) {
		arr[i].ident = rename_ident(r, arr[i].ident);
		arr[i].signature = rename_ident(r, arr[i].signature);
		rename_generics(arr[i].generics, r);
	}
}

static void
rename_members(intptr members, int n, FileRename *r, Bool rename_field_names)
{
	SMember *m = (SMember*) ftptr(&ftast, members);
	for (int i = 0; i < n; i++) {
		if (rename_field_names) {
			m[i].ident = rename_ident(r, m[i].ident);
		}
		m[i].type = rename_ident(r, m[i].type);
	}
}

static void
rename_expr_array(intptr params, int n, FileRename *r)
{
	intptr *p = (intptr*) ftptr(&ftast, params);
	for (int i = 0; i < n; i++) {
		rename_expr(p[i], r);
	}
}

static void
rename_expr(intptr expr, FileRename *r)
{
	if (expr == -1) {
		return;
	}
	UnknownExpr *e = (UnknownExpr*) ftptr(&ftast, expr);
	switch (*e) {
	case ENONE:
	case ECSTI:
	case ECSTF:
	case ECSTS:
	case ETRUE:
	case EFALSE:
		break;
	case EMEM: {
		Mem *m = (Mem*) e;
		m->addr = rename_ident(r, m->addr);
		break;
	}
	case EBINOP: {
		EBinop *b = (EBinop*) e;
		rename_expr(b->left, r);
		rename_expr(b->right, r);
		if (b->type != -1) b->type = rename_ident(r, b->type);
		if (b->optype != -1) b->optype = rename_ident(r, b->optype);
		break;
	}
	case EUNOP: {
		EUnop *u = (EUnop*) e;
		rename_expr(u->expr, r);
		if (u->type != -1) u->type = rename_ident(r, u->type);
		if (u->istype && u->ttype != -1) u->ttype = rename_ident(r, u->ttype);
		break;
	}
	case ECALL: {
		ECall *c = (ECall*) e;
		rename_expr(c->expr, r);
		rename_expr_array(c->params, c->nparam, r);
		if (c->type != -1) c->type = rename_ident(r, c->type);
		break;
	}
	case EACCESS: {
		EAccess *a = (EAccess*) e;
		rename_expr(a->expr, r);
		// Member / method names are not top-level identifiers.
		if (a->type != -1) a->type = rename_ident(r, a->type);
		break;
	}
	case ESUBSCR: {
		ESubscr *s = (ESubscr*) e;
		rename_expr(s->expr, r);
		rename_expr(s->idxexpr, r);
		if (s->type != -1) s->type = rename_ident(r, s->type);
		break;
	}
	case ESTRUCT: {
		EStruct *s = (EStruct*) e;
		s->ident = rename_ident(r, s->ident);
		EElem *el = (EElem*) ftptr(&ftast, s->elems);
		for (int i = 0; i < s->nelem; i++) {
			rename_expr(el[i].expr, r);
			if (el[i].type != -1) el[i].type = rename_ident(r, el[i].type);
		}
		break;
	}
	case ECAST: {
		ECast *c = (ECast*) e;
		rename_expr(c->expr, r);
		c->type = rename_ident(r, c->type);
		break;
	}
	default:
		break;
	}
}

static void
rename_stmt(intptr stmt, FileRename *r, Bool inmodule)
{
	if (stmt == -1) {
		return;
	}
	UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, stmt);
	switch (*u) {
	case SNOP:
	case SBREAK:
	case SCONTINUE:
	case SIMPORT:
		break;
	case SDECL: {
		SDecl *d = (SDecl*) u;
		d->ident = rename_ident(r, d->ident);
		d->type = rename_ident(r, d->type);
		rename_expr(d->expr, r);
		break;
	}
	case SASSIGN: {
		SAssign *a = (SAssign*) u;
		a->ident = rename_ident(r, a->ident);
		rename_expr(a->expr, r);
		break;
	}
	case SRETURN: {
		SReturn *ret = (SReturn*) u;
		rename_expr(ret->expr, r);
		break;
	}
	case SIF: {
		SIf *s = (SIf*) u;
		rename_expr(s->cond, r);
		rename_stmt(s->ifstmt, r, inmodule);
		rename_stmt(s->elsestmt, r, inmodule);
		break;
	}
	case SSEQ: {
		SSeq *s = (SSeq*) u;
		rename_stmt(s->stmt, r, inmodule);
		rename_stmt(s->nxt, r, inmodule);
		break;
	}
	case SBLOCK: {
		SBlock *b = (SBlock*) u;
		rename_stmt(b->stmt, r, inmodule);
		break;
	}
	case SFOR: {
		SFor *f = (SFor*) u;
		rename_stmt(f->stmt1, r, inmodule);
		rename_expr(f->expr, r);
		rename_stmt(f->stmt2, r, inmodule);
		rename_stmt(f->forstmt, r, inmodule);
		break;
	}
	case SWHILE: {
		SWhile *w = (SWhile*) u;
		rename_expr(w->cond, r);
		rename_stmt(w->stmt, r, inmodule);
		break;
	}
	case SEXPR: {
		SExpr *e = (SExpr*) u;
		rename_expr(e->expr, r);
		break;
	}
	case SCALL: {
		SCall *c = (SCall*) u;
		c->ident = rename_ident(r, c->ident);
		rename_expr_array(c->params, c->nparam, r);
		break;
	}
	case SACCESSMOD: {
		SAccessMod *a = (SAccessMod*) u;
		a->mod = rename_ident(r, a->mod);
		SCall *c = (SCall*) ftptr(&ftast, a->stmt);
		// The method name after `.` is not a top-level identifier.
		rename_expr_array(c->params, c->nparam, r);
		break;
	}
	case SEXPRASSIGN: {
		SExprAssign *a = (SExprAssign*) u;
		rename_expr(a->left, r);
		rename_expr(a->right, r);
		break;
	}
	case SFUN:
	case SSIGN: {
		SFun *f = (SFun*) u;
		if (!inmodule) {
			f->ident = rename_ident(r, f->ident);
		}
		f->type = rename_ident(r, f->type);
		rename_members(f->params, f->nparam, r, 1);
		rename_stmt(f->stmt, r, inmodule);
		break;
	}
	case SSTRUCT: {
		SStruct *s = (SStruct*) u;
		if (!inmodule) {
			s->ident = rename_ident(r, s->ident);
		}
		rename_members(s->members, s->nmember, r, 0);
		break;
	}
	case SENUM: {
		SEnum *en = (SEnum*) u;
		if (!inmodule) {
			en->ident = rename_ident(r, en->ident);
		}
		SEnumMember *ms = (SEnumMember*) ftptr(&ftast, en->members);
		for (int i = 0; i < en->nmember; i++) {
			rename_expr(ms[i].expr, r);
		}
		break;
	}
	case SMODSIGN: {
		SModSign *s = (SModSign*) u;
		s->ident = rename_ident(r, s->ident);
		rename_generics(s->generics, r);
		rename_signatures(s->signatures, r);
		intptr *stmts = (intptr*) ftptr(&ftast, s->stmts);
		for (int i = 0; i < s->nstmt; i++) {
			rename_stmt(stmts[i], r, 1);
		}
		break;
	}
	case SMODIMPL:
	case SDECLMODIMPL: {
		SModImpl *s = (SModImpl*) u;
		s->ident = rename_ident(r, s->ident);
		s->signature = rename_ident(r, s->signature);
		rename_generics(s->generics, r);
		rename_signatures(s->modules, r);
		intptr *stmts = (intptr*) ftptr(&ftast, s->stmts);
		for (int i = 0; i < s->nstmt; i++) {
			rename_stmt(stmts[i], r, 1);
		}
		break;
	}
	case SMODSKEL:
	case SDECLMODSKEL: {
		SModSkel *s = (SModSkel*) u;
		s->ident = rename_ident(r, s->ident);
		s->signature = rename_ident(r, s->signature);
		intptr *stmts = (intptr*) ftptr(&ftast, s->stmts);
		for (int i = 0; i < s->nstmt; i++) {
			rename_stmt(stmts[i], r, 1);
		}
		break;
	}
	case SMODDEF: {
		SModDef *s = (SModDef*) u;
		s->ident = rename_ident(r, s->ident);
		s->skeleton = rename_ident(r, s->skeleton);
		rename_generics(s->generics, r);
		rename_signatures(s->modules, r);
		break;
	}
	default:
		break;
	}
}

static void
rename_symbols_in_table(Symbols *table, int fid, Bool update_ident)
{
	Symbol *sym = (Symbol*) ftptr(&ftsym, table->array);
	for (int i = 0; i < table->nsym; i++) {
		if (sym[i].file != fid) {
			continue;
		}
		if (update_ident) {
			sym[i].ident = rename_ident(&file_rename[fid], sym[i].ident);
		} else {
			rename_stmt(sym[i].stmt, &file_rename[fid], 0);
		}
	}
}

static void
walk_file_asts(int fid)
{
	rename_symbols_in_table(&typesym, fid, 0);
	rename_symbols_in_table(&identsym, fid, 0);
	rename_symbols_in_table(&signatures, fid, 0);
	for (int i = 0; i < NMODSYM; i++) {
		rename_symbols_in_table(modsym + i, fid, 0);
	}
}

static void
update_file_symbols(int fid)
{
	rename_symbols_in_table(&typesym, fid, 1);
	rename_symbols_in_table(&identsym, fid, 1);
	rename_symbols_in_table(&signatures, fid, 1);
	for (int i = 0; i < NMODSYM; i++) {
		rename_symbols_in_table(modsym + i, fid, 1);
	}
}

static void
set_file_dir(int fid, const char *path)
{
	if (strcmp(path, "<stdin>") == 0) {
		snprintf(file_dir[fid], sizeof(file_dir[fid]), ".");
		return;
	}
	const char *slash = strrchr(path, '/');
	if (slash == NULL) {
		snprintf(file_dir[fid], sizeof(file_dir[fid]), ".");
	} else if (slash == path) {
		snprintf(file_dir[fid], sizeof(file_dir[fid]), "/");
	} else {
		size_t len = (size_t)(slash - path);
		if (len >= sizeof(file_dir[fid])) {
			len = sizeof(file_dir[fid]) - 1;
		}
		memcpy(file_dir[fid], path, len);
		file_dir[fid][len] = '\0';
	}
}

static int
add_file_path(const char *canon)
{
	for (int i = 0; i < nfiles; i++) {
		if (strcmp(file_path[i], canon) == 0) {
			return i;
		}
	}
	if (nfiles >= MAXFILES) {
		ERR("Too many imported files (maximum %d).", MAXFILES);
		return -1;
	}
	int id = nfiles++;
	snprintf(file_path[id], sizeof(file_path[id]), "%s", canon);
	set_file_dir(id, canon);
	file_nedge[id] = 0;
	file_imp_begin[id] = 0;
	file_imp_end[id] = 0;
	memset(&file_rename[id], 0, sizeof(file_rename[id]));
	return id;
}

static Bool
try_candidate(const char *cand, char *out)
{
	if (access(cand, R_OK) != 0) {
		return 0;
	}
	char resolved[PATH_MAX];
	if (realpath(cand, resolved) != NULL) {
		snprintf(out, PATH_MAX, "%s", resolved);
	} else {
		snprintf(out, PATH_MAX, "%s", cand);
	}
	return 1;
}

static Bool
resolve_import_path(int fromfid, const char *raw, char *out)
{
	char cand[PATH_MAX];
	if (raw[0] == '/') {
		return try_candidate(raw, out);
	}
	snprintf(cand, sizeof(cand), "%.3500s/%.500s", file_dir[fromfid], raw);
	if (try_candidate(cand, out)) {
		return 1;
	}
	for (int i = 0; i < ninclude_dirs; i++) {
		snprintf(cand, sizeof(cand), "%.3500s/%.500s", include_dirs[i], raw);
		if (try_candidate(cand, out)) {
			return 1;
		}
	}
	return 0;
}

static Bool
parse_one_file(int fid)
{
	int fdin = 0;
	Bool closefd = 0;
	if (!(fid == 0 && root_is_stdin)) {
		fdin = open(file_path[fid], O_RDONLY);
		if (fdin < 0) {
			ERR("Imported file \"%s\" not found or cannot be opened.", file_path[fid]);
			return 0;
		}
		closefd = 1;
	}
	lex_reset(fdin);

	ETok *tlst = NULL;
	int ntok = 0;
	int cap = 0;
	Tok t;
	do {
		t = getnext();
		if (t.type != SPC && t.type != NEWLINE) {
			if (ntok >= cap) {
				int ncap = cap == 0 ? 1024 : cap * 2;
				ETok *nlst = realloc(tlst, sizeof(ETok) * (size_t)ncap);
				if (nlst == NULL) {
					ERR("Out of memory while reading <%s>.", file_path[fid]);
					free(tlst);
					if (closefd) close(fdin);
					return 0;
				}
				tlst = nlst;
				cap = ncap;
			}
			tlst[ntok++] = t.type;
		}
	} while (t.type != EOI);
	if (closefd) {
		close(fdin);
	}

	file_imp_begin[fid] = imports.nstmt;
	int res = parse_tokens(tlst, &signatures, &identsym, &typesym, modsym, &pubsym, &imports, fid);
	free(tlst);
	if (res < 0) {
		return 0;
	}
	file_imp_end[fid] = imports.nstmt;

	intptr *impstmts = (intptr*) ftptr(&ftsym, imports.stmts);
	for (int idx = file_imp_begin[fid]; idx < file_imp_end[fid]; idx++) {
		SImport *imp = (SImport*) ftptr(&ftast, impstmts[idx]);
		const char *raw = (const char*) ftptr(&ftlit, imp->lit);
		char resolved[PATH_MAX];
		if (!resolve_import_path(fid, raw, resolved)) {
			ERR("Imported file \"%s\" not found (searched relative to the importing file and -I directories).", raw);
			return 0;
		}
		int tid = add_file_path(resolved);
		if (tid < 0) {
			return 0;
		}
		if (file_nedge[fid] < MAXFILES) {
			file_edges[fid][file_nedge[fid]++] = tid;
		}
	}
	return 1;
}

static Bool
cycle_dfs(int u, int *state, int *stack, int depth)
{
	state[u] = 1;
	stack[depth] = u;
	for (int e = 0; e < file_nedge[u]; e++) {
		int v = file_edges[u][e];
		if (state[v] == 0) {
			if (!cycle_dfs(v, state, stack, depth + 1)) {
				return 0;
			}
		} else if (state[v] == 1) {
			int start = 0;
			while (start < depth && stack[start] != v) {
				start++;
			}
			char msg[16384];
			int off = snprintf(msg, sizeof(msg), "Import cycle detected: ");
			for (int i = start; i <= depth; i++) {
				off += snprintf(msg + off, off < (int)sizeof(msg) ? sizeof(msg) - (size_t)off : 0,
				                "%s%s", i == start ? "" : " -> ", file_path[stack[i]]);
				if (off >= (int)sizeof(msg)) {
					off = (int)sizeof(msg) - 1;
					break;
				}
			}
			snprintf(msg + off, off < (int)sizeof(msg) ? sizeof(msg) - (size_t)off : 0,
			         " -> %s", file_path[v]);
			ERR("%s", msg);
			return 0;
		}
	}
	state[u] = 2;
	return 1;
}

static Bool
check_import_cycles(void)
{
	int state[MAXFILES] = {0};
	int stack[MAXFILES] = {0};
	for (int i = 0; i < nfiles; i++) {
		if (state[i] == 0) {
			if (!cycle_dfs(i, state, stack, 0)) {
				return 0;
			}
		}
	}
	return 1;
}

static void
compute_visibility(uint64_t *visible)
{
	for (int i = 0; i < nfiles; i++) {
		uint64_t mask = 1ULL << i;
		int stack[MAXFILES];
		int top = 0;
		stack[top++] = i;
		while (top > 0) {
			int u = stack[--top];
			for (int e = 0; e < file_nedge[u]; e++) {
				int v = file_edges[u][e];
				if ((mask & (1ULL << v)) == 0) {
					mask |= 1ULL << v;
					if (top < MAXFILES) {
						stack[top++] = v;
					}
				}
			}
		}
		visible[i] = mask;
	}
}

typedef struct {
	Symbols *table;
} TopTable;

static void
collect_private_names(void)
{
	Symbols *tables[4 + NMODSYM];
	int nt = 0;
	tables[nt++] = &typesym;
	tables[nt++] = &identsym;
	tables[nt++] = &signatures;
	for (int i = 0; i < NMODSYM; i++) {
		tables[nt++] = modsym + i;
	}
	for (int fid = 0; fid < nfiles; fid++) {
		for (int ti = 0; ti < nt; ti++) {
			Symbol *sym = (Symbol*) ftptr(&ftsym, tables[ti]->array);
			for (int i = 0; i < tables[ti]->nsym; i++) {
				if (sym[i].file != fid || sym[i].pub) {
					continue;
				}
				analyzer_add_private(sym[i].ident, fid);
				if (nfiles <= 1) {
					continue;
				}
				UnknownStmt *u = (UnknownStmt*) ftptr(&ftast, sym[i].stmt);
				if (*u == SSIGN) {
					// Plain external prototypes keep their C/linkage name.
					continue;
				}
				if (fid == 0 && strcmp(identstr(sym[i].ident), "main") == 0) {
					continue;
				}
				FileRename *r = &file_rename[fid];
				Bool already = 0;
				for (int k = 0; k < r->n; k++) {
					if (r->map[k].from == sym[i].ident) {
						already = 1;
						break;
					}
				}
				if (already) {
					continue;
				}
				if (r->n >= MAXPRIVATE) {
					ERR("Too many private declarations in file <%s>.", file_path[fid]);
					return;
				}
				r->map[r->n].from = sym[i].ident;
				r->map[r->n].to = make_mangled_ident(sym[i].ident, fid);
				r->n++;
			}
		}
	}
}

static void
apply_private_mangling(void)
{
	for (int fid = 0; fid < nfiles; fid++) {
		if (file_rename[fid].n == 0) {
			continue;
		}
		walk_file_asts(fid);
		update_file_symbols(fid);
	}
}

static void
parse_include_env(void)
{
	const char *env = getenv("CHI_INCLUDES");
	if (env == NULL || env[0] == '\0') {
		return;
	}
	const char *p = env;
	while (*p != '\0' && ninclude_dirs < MAXINCLUDE) {
		const char *colon = strchr(p, ':');
		size_t len = colon != NULL ? (size_t)(colon - p) : strlen(p);
		if (len > 0) {
			if (len >= sizeof(include_dirs[0])) {
				len = sizeof(include_dirs[0]) - 1;
			}
			memcpy(include_dirs[ninclude_dirs], p, len);
			include_dirs[ninclude_dirs][len] = '\0';
			ninclude_dirs++;
		}
		if (colon == NULL) {
			break;
		}
		p = colon + 1;
	}
}

int
main(int argc, char *argv[])
{
	gen_set_exe_path(argv[0]);
	const char *input = NULL;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "-I") == 0) {
			if (i + 1 >= argc) {
				ERR("Option -I expects a directory.");
				return 1;
			}
			if (ninclude_dirs >= MAXINCLUDE) {
				ERR("Too many -I directories.");
				return 1;
			}
			snprintf(include_dirs[ninclude_dirs], sizeof(include_dirs[0]), "%s", argv[++i]);
			ninclude_dirs++;
		} else if (strncmp(argv[i], "-I", 2) == 0 && argv[i][2] != '\0') {
			if (ninclude_dirs >= MAXINCLUDE) {
				ERR("Too many -I directories.");
				return 1;
			}
			snprintf(include_dirs[ninclude_dirs], sizeof(include_dirs[0]), "%s", argv[i] + 2);
			ninclude_dirs++;
		} else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
			fprintf(stderr, "usage: gen [-I dir]... [file.chi]\n");
			return 0;
		} else if (argv[i][0] == '-') {
			ERR("Unknown option: %s", argv[i]);
			return 1;
		} else if (input == NULL) {
			input = argv[i];
		} else {
			ERR("Too many input files.");
			return 1;
		}
	}
	parse_include_env();
	const char *root_include = gen_repo_root();
	if (root_include != NULL && root_include[0] != '\0' && ninclude_dirs < MAXINCLUDE) {
		Bool seen = 0;
		for (int i = 0; i < ninclude_dirs; i++) {
			if (strcmp(include_dirs[i], root_include) == 0) {
				seen = 1;
				break;
			}
		}
		if (!seen) {
			snprintf(include_dirs[ninclude_dirs], sizeof(include_dirs[0]), "%s", root_include);
			ninclude_dirs++;
		}
	}

	int pagesz = getpgsz();

	POK(ftnew(&ftident, 20 * pagesz) != 0, "fail to create a FatArena");
	ftalloc(&ftident, NKEYWORDS + 1);// burn significant int

	POK(ftnew(&ftimmed, 20 * pagesz) != 0, "fail to create a FatArena");
	ftalloc(&ftimmed, NKEYWORDS + 1);// burn significant int

	POK(ftnew(&ftlit, 20 * pagesz) != 0, "fail to create a FatArena");
	ftalloc(&ftlit, NKEYWORDS + 1);// burn significant int

	POK(ftnew(&fttmp, 20 * pagesz) != 0, "fail to create a FatArena");
	POK(ftnew(&ftast, 100 * pagesz) != 0, "fail to create a FatArena");
	POK(ftnew(&ftsym, 512 * pagesz) != 0, "fail to create a FatArena");

	POK(ftnew(&ftcode, 200 * pagesz) != 0, "fail to create a FatArena");

	identsym.array     = ftalloc(&ftsym, sizeof(Symbol) * pagesz);
	funsym.array       = ftalloc(&ftsym, sizeof(Symbol) * pagesz);
	typesym.array      = ftalloc(&ftsym, sizeof(Symbol) * pagesz);
	signatures.array   = ftalloc(&ftsym, sizeof(Symbol) * pagesz);
	genstructsym.array = ftalloc(&ftsym, sizeof(Symbol) * pagesz);

	for (int i = 0; i < NMODSYM; i++) {
		modsym[i].array = ftalloc(&ftsym, sizeof(Symbol) * pagesz);
	}

	pubsym.stmts = ftalloc(&ftsym, sizeof(intptr) * pagesz);
	imports.stmts = ftalloc(&ftsym, sizeof(intptr) * pagesz);

	// -------------------- Alloc lang types
	int type = -1;
	for (unsigned long i = 0; i < NLANGTYPE; i++) {
		if (typeoffset == -1) {
			typeoffset = stri_insert(langtypes[i]);
			type = typeoffset;
		} else if (i == NLANGTYPE - 1) {
			typeend = stri_insert(langtypes[i]);
			type = typeend;
		} else {
			type = stri_insert(langtypes[i]);
		}

		// save conversion table.
		langtype2ident[i] = type;
		ident2langtype[type - typeoffset] = i;
	}

	// -------------------- Loading, parsing and imports
	if (input != NULL) {
		char resolved[PATH_MAX];
		if (realpath(input, resolved) == NULL) {
			ERR("Source file \"%s\" not found.", input);
			return 1;
		}
		if (add_file_path(resolved) < 0) {
			return 1;
		}
		root_is_stdin = 0;
	} else {
		root_is_stdin = 1;
		if (add_file_path("<stdin>") < 0) {
			return 1;
		}
	}

	int parsed = 0;
	while (parsed < nfiles) {
		if (!parse_one_file(parsed)) {
			return 1;
		}
		parsed++;
	}

	if (!check_import_cycles()) {
		return 1;
	}

	uint64_t visible[MAXFILES] = {0};
	compute_visibility(visible);
	analyzer_reset_files(nfiles, visible);

	// Private top-level names of imported files (and of the root when building
	// a multi-file program) are mangled so they cannot collide in C.
	if (nfiles > 1) {
		collect_private_names();
		apply_private_mangling();
	}

	// -------------------- Analyzing
	intptr info = ftalloc(&ftsym, sizeof(SymInfo) * pagesz);
	if (info < 0) {
		ERR("Out of memory allocating symbol information.");
		return 1;
	}
	syminfo = (SymInfo*) ftptr(&ftsym, info);
	nsym = 0;

	Symbol *sym = (Symbol*) ftptr(&ftsym, typesym.array);
	for (int i = 0; i < typesym.nsym; i++) {
		analyzer_setfile(sym[i].file);
		UnknownStmt* str = (UnknownStmt*) ftptr(&ftast, sym[i].stmt);
		if (!analyzetype(str)) {
			return 1;
		}
	}

	Symbol *symd = (Symbol*) ftptr(&ftsym, identsym.array);
	for (int i = 0; i < identsym.nsym; i++) {
		analyzer_setfile(symd[i].file);
		SDecl *decl = (SDecl*) ftptr(&ftast, symd[i].stmt);
		if (!analyzeglobalcst(decl, nsym, symd[i].file, symd[i].pub)) {
			return 1;
		}
		nsym++;
	}
	/* printsymbolsinfo(stdout, nsym); */

	Symbol *symsign = (Symbol*) ftptr(&ftsym, modsym[MODSIGN].array);
	for (int i = 0; i < modsym[MODSIGN].nsym; i++) {
		analyzer_setfile(symsign[i].file);
		SModSign *s = (SModSign*) ftptr(&ftast, symsign[i].stmt);
		if (!analyzemodsign(s)) {
			return 1;
		}
	}

	Symbol *symimpl = (Symbol*) ftptr(&ftsym, modsym[MODIMPL].array);
	for (int i = 0; i < modsym[MODIMPL].nsym; i++) {
		analyzer_setfile(symimpl[i].file);
		SModImpl *s = (SModImpl*) ftptr(&ftast, symimpl[i].stmt);
		if (!analyzemodimpl(s)) {
			return 1;
		}
	}

	Symbol *symskel = (Symbol*) ftptr(&ftsym, modsym[MODSKEL].array);
	for (int i = 0; i < modsym[MODSKEL].nsym; i++) {
		analyzer_setfile(symskel[i].file);
		SModSkel *s = (SModSkel*) ftptr(&ftast, symskel[i].stmt);
		if (!analyzemodskel(s)) {
			return 1;
		}
	}

	Symbol *symdef = (Symbol*) ftptr(&ftsym, modsym[MODDEF].array);
	for (int i = 0; i < modsym[MODDEF].nsym; i++) {
		analyzer_setfile(symdef[i].file);
		SModDef *s = (SModDef*) ftptr(&ftast, symdef[i].stmt);
		if (!analyzemoddef(s)) {
			return 1;
		}
	}

	Symbol *symf = (Symbol*) ftptr(&ftsym, signatures.array);
	for (int i = 0; i < signatures.nsym; i++) {
		analyzer_setfile(symf[i].file);
		intptr stmt = symf[i].stmt;
		SFun* fun = (SFun*) ftptr(&ftast, stmt);
		if (!analyzefun(NULL, fun, stmt, nsym)) {
			return 1;
		}
	}

	if (!analyzepub(&pubsym)) {
		return 1;
	}
	/*
	printsymbols(stdout, &typesym);
	printsymbols(stdout, &identsym);
	printsymbols(stdout, &funsym);
	*/

	/*
	for (int i = 0; i < NMODSYM; i++) {
		printsymbols(stdout, modsym + i);
	}
	*/


	// -------------------- C0 Generation
	char *code = 0;
	int idx = ftalloc(&ftcode, 1);
	code = (char*)ftptr(&ftcode, idx);
	size_t sz = gen(code, typesym, identsym, signatures, funsym, modsym, pubsym);
	if (sz == 0) {
		return 1;
	}
	/* dump to stdout */
	if (write(1, code, sz) != (ssize_t) sz) {
		perror("write");
		return 1;
	}
	return 0;
}
