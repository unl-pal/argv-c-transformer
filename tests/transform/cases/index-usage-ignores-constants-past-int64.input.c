/* An unsigned constant past INT64_MAX is no usable index bound; it is skipped, not converted. */
int last(int *p) { return p[0xFFFFFFFFFFFFFFFFUL]; }
int mask(unsigned long *p, int n) { return p[n] == 0xFFFFFFFFFFFFFFFFUL; }
