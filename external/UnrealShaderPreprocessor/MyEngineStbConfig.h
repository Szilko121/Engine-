#pragma once
#include <stddef.h>
static inline size_t StbLcgNext(void)
{
    static __declspec(thread) unsigned long long current = 0x31415926;
    size_t next = (size_t)current;
    current = current * 0x27BB2EE687B0B0FDULL + 0xB504F32DULL;
    return next;
}
#define STB_LCG_NEXT() StbLcgNext()
