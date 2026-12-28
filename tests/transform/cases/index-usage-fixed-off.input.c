// Under clampFixedArrays=false: only the pointer index is clamped.
int local(int *a, int i, int j) {
  int buf[4] = {0};
  return buf[i] + a[j];
}
