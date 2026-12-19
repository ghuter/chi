#ifndef GEN_H
#define GEN_H

/*
  generates C0 code into `code`
  returns the number of bytes written
*/
size_t gen(char *code, Symbols typesym, Symbols identsym, Symbols signatures, Symbols funsym, Symbols modsym[NMODSYM], StmtArray pubsym);
void gen_set_exe_path(const char *argv0);
const char *gen_repo_root(void);

#endif
