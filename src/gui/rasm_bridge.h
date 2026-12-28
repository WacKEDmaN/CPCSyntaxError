/* CPCSyntaxError GUI — RASM, called from C++. See rasm_bridge.c. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

struct s_rasm_info;

enum {
    RASM_SYNTAX_RASM = 0,    /* rasm's defaults */
    RASM_SYNTAX_MAXAM = 1,   /* -m */
    /* 2, 3 and 5 were AS80, UZ80 and Pasmo: RASM 3.4.0 took them out. The numbers are in
       settings files, so the others keep theirs. */
    RASM_SYNTAX_DAMS = 4,    /* -dams */
    RASM_SYNTAX_WINAPE = 6   /* WinAPE: -m -amper */
};

/* Returns rasm's result (0 = assembled). *fatal is non-zero when rasm gave up and
 * called exit(); the result is then -1 and *info may be NULL. */
int rasm_bridge_assemble(const char* source, int length, int syntax,
                         unsigned char** out, int* outLength, struct s_rasm_info** info, int* fatal);
void rasm_bridge_free(unsigned char* out, struct s_rasm_info* info);
/* The built-in RASM's version, as rasm.h gives it ("3.4.0"). */
const char* rasm_bridge_version(void);

#ifdef __cplusplus
}
#endif
