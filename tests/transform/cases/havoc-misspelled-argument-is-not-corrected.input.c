int total;
int keyval(int a) { return a + 1; }

// totl is undeclared: the call is left as written, not havocked as keyval(total).
int f(void) { return keyval(totl); }
