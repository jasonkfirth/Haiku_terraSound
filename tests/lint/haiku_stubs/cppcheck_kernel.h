/* Project: Haiku Terra Sound; File: cppcheck_kernel.h
   Purpose: Adapt integer formats for Cppcheck unix64 analysis.
   Responsibilities: Supply declarations; does NOT define a native ABI. */
#include "syntax_adapter.h"
#undef B_PRIu64
#define B_PRIu64 "lu"
#undef B_PRId64
#define B_PRId64 "ld"
#undef B_PRIx64
#define B_PRIx64 "lx"
#undef B_PRIxPHYSADDR
#define B_PRIxPHYSADDR "lx"
#undef B_PRIxADDR
#define B_PRIxADDR "lx"
#undef B_PRIdBIGTIME
#define B_PRIdBIGTIME "ld"
#undef B_PRIuSIZE
#define B_PRIuSIZE "zu"
/* end of cppcheck_kernel.h */
