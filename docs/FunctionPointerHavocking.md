# Function-Pointer Havocking

Status: **not supported.** A function pointer anywhere a pointer plan reaches
(a parameter, a `T **` element, a record field at any depth, an array of
function pointers) makes the plan non-viable, so the function is not harnessed
or, for a call's return value, the call is rejected and its caller discarded.
Depth 0 is the exception: it never looks inside its storage, so function
pointers inside it are left as nondet bytes along with everything else.

This note records what supporting them would involve.

## What a function-pointer field is

A struct member that holds a function rather than data, invoked indirectly:

```c
struct binarysink {
    void (*write)(struct binarysink *, const void *data, size_t len);
};

void put(struct binarysink *s, const char *str) {
    s->write(s, str, strlen(str));   // calls whichever function is stored
}
```

It is C's callback/vtable idiom. In the depth-1 corpus run (2026-09-29),
PuTTY's `struct sftp_packet` alone accounted for 1,430 storage sites through
its embedded `binarysink_`/`binarysource_` members, and many other record
types carry one or two callbacks.

## Options

| Option | Callee only stores/tests the field | Callee calls through it |
|---|---|---|
| **non-viable** (current) | function dropped | function dropped |
| **null** (`= 0`) | fine | call through a null function pointer: UB, reported as an invalid pointer |
| **stub** | fine | behaves like a havocked direct call |

Null makes every path that calls the callback fail immediately, which is a
shallow, repetitive benchmark and incompatible with `unreach-call` and
`termination` (both require UB-free tasks). Non-viable is safe but loses every
record type with a callback.

## The stub approach

Emit a function with the field's exact signature and assign it to the slot:

```c
static void __havoc_fn0(struct binarysink *a, const void *b, size_t c) { }
static int  __havoc_fn1(int a) { return __VERIFIER_nondet_int(); }

__h0[__i0].write = __havoc_fn0;
```

An indirect call then does what the transform already does to a direct call
into an in-file function: arguments ignored, result nondet. That keeps the
transform intraprocedural and consistent with `HavocCallsVisitor`. It would
also make top-level function-pointer *parameters* viable, which nothing else
does.

Details to settle:

- **Signature source.** The slot's `FunctionProtoType` supplies return and
  parameter types. Dedupe stubs by canonical type, so one stub serves every slot
  of that signature.
- **Return values.** Primitive returns use the existing
  `verifierSuffixForType`; `void` returns have an empty body. Pointer returns
  are the hard case: the stub has no caller statement to hoist storage above,
  so it would need `static` storage inside the stub (one block shared by every
  call, which aliases across calls) or stay non-viable. Aggregate returns stay
  non-viable, matching `classifyCall`.
- **Out-parameters.** The stub writes nothing through its pointer arguments.
  Same as a havocked direct call, whose callee writes are already discarded,
  but it means a callback that fills a buffer leaves the caller's buffer
  untouched, not nondet.
- **Unprototyped and variadic pointers.** `int (*f)()` has no parameter list
  to copy; `int (*f)(const char *, ...)` needs a `...` stub. Both are legal to
  emit but worth a test each.
- **Placement.** Stubs go in the prelude after the forward declarations, since
  their parameter types may name records that need them (the prototype-scope
  rule in CLAUDE.md applies). Being text edits, they are absent from the AST
  `MainGenConsumer` harnesses, and the `__havoc_` prefix already exempts them
  from verify's thresholds (`isVerifierGenerated`).
- **Properties.** Stubs introduce no UB, so they are compatible with every
  property; `selectProperties` needs no change.

## Alternative: nondet choice among real functions

Assign one of the in-file functions with a matching signature, picked by
nondet. That is closer to real behaviour, and what CBMC's function-pointer
removal does internally, but it makes the benchmark interprocedural, which
goes against the transform's current design. Revisit once interprocedural
analysis is on the table, alongside the header-closure "prototype only" switch.
