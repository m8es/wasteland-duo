// Stand-ins for the phone, for play-testing on a computer:
// PAD_SIZE=2670x1878 PAD_INSETS=left,top,right,bottom
#include "pad.h"

#if !defined(__APPLE__)
#include <stdio.h>
#include <stdlib.h>

void padPhoneInsets(int* l, int* t, int* r, int* b)
{
    *l = *t = *r = *b = 0;
    if (const char* s = getenv("PAD_INSETS")) sscanf(s, "%d,%d,%d,%d", l, t, r, b);
}

bool padPhoneSize(int* w, int* h)
{
    const char* s = getenv("PAD_SIZE");
    return s != nullptr && sscanf(s, "%dx%d", w, h) == 2;
}

void padPhoneBump(int) { }

void padPhoneStay(bool) { }

#endif
