#include <stddef.h>

struct node {
  int value;
  char *name;
  struct node *next;
};

struct tree {
  int key;
  struct tree *left;
  struct tree *right;
};

/* Walks the chain to its NULL; each node has its own name storage. */
int list_sum(struct node *n) {
  int sum = 0;
  for (; n != NULL; n = n->next)
    sum += n->value + n->name[0];
  return sum;
}

/* Every node's children are nodes until the last level, whose children are NULL. */
int tree_height(struct tree *t) {
  if (t == NULL) return 0;
  int l = tree_height(t->left);
  int r = tree_height(t->right);
  return 1 + (l > r ? l : r);
}

struct node *lookup(int key);

/* A havocked return gets the same chain, in static storage. */
int first_two(int key) {
  struct node *n = lookup(key);
  return n->value + n->next->value;
}
