// film_hot_e.c - film_hot.c again, for the SymbOS engine's place in SRAM (ub_port.h: UB_ENGINE_SYM)
#include "ub_port.h"
#define FILM_HOT(name) name##_e
#define FC_FN UB_ENGINE_SYM
#if defined(UB_DEVICE) && UB_DEVICE
#define FC_DATA __attribute__((section(".engine_sym.data.const")))
#else
#define FC_DATA
#endif
#include "film_hot.c"
