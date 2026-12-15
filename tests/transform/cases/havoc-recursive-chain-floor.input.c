struct node {
  int value;
  struct node *next;
};

/* Four nodes dereferenced without a NULL check: a caller passes at least four, so the chain
   is four long instead of havocRecursionDepth's three. */
int fourth(struct node *n) {
  return n->next->next->next->value;
}

struct node *head(void);

/* The same floor applies to a havocked return in this function. */
int fourth_of_head(void) {
  struct node *h = head();
  return (*h).next[0].next->next->value;
}
