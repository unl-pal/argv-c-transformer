typedef struct { void (*mdelay)(unsigned ms); } UTIL;

static UTIL util;

#define MDELAY(n) (util.mdelay(n))

int init(int v) {
  MDELAY(10);
  return v + 1;
}
