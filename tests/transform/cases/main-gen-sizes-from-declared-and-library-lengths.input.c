#include <string.h>

// A declared char bound sizes the storage, plus one byte for the fill's terminator.
void clear(char buf[32]) { memset(buf, 0, 32); }

// A constant library length is in bytes: 64 of them is 16 ints.
void zero(int *p) { memset(p, 0, 64); }

// The larger of the default and the evidence wins.
void small(int *p) { memset(p, 0, 4); }

// With no other evidence the declared bound still sizes the storage.
int first(char name[8]) { return name[0]; }
