Spot-checked the 67 files in conc-repos-benchmarks/. Structure (.c/.i/.yml triples, format_version, property blocks) is sound, and everything passes clang -fsyntax-only. But two real bugs turned up, both specific to concurrency handling:

1. Thread-entry function bodies get silently stripped, leaving pthread_create pointing at nothing.
At least 10/67 benchmarks (bagder_curl_docs_examples_threaded.c, EricLion_cloud_timerlib.c, and 8 of the Lpop-Rom_android... pthread/semaphore tests) reference a static function via pthread_create(..., worker, ...) whose body was already deleted back at the filter stage — because that worker function alone didn't meet the per-function complexity thresholds (ForLoops etc.), so RemoveConsumer stripped it, unaware it's actually a thread entry point. I checked HavocCallsVisitor.cpp: it only rewrites CallExpr callees (getDirectCallee()), never DeclRefExprs passed as function-pointer arguments, so nothing patches the dangling reference afterward. Confirmed the real damage by actually linking bagder_curl_docs_examples_threaded.c — undefined reference to 'pull_one_url'. checkCompilable() in Verifier.cpp only runs -fsyntax-only, which doesn't require definitions, so this class of breakage sails through the "keepCompilesOnly" gate undetected. Since most SV-COMP verifiers analyze the single .i without a separate link step, calling through a genuinely bodyless function is likely to either error out or get treated as a no-op — either way the "thread" being spawned does nothing observable, defeating the point of a concurrency benchmark.

2. Synthesized main() calls a thread worker synchronously, hanging before original_main ever runs.
In djblue_semaphores_main.c, MainGenConsumer emits:
int main(void) {
  tweeter();
  streamer();
  ...
  original_main(argc, __havoc_argv_fill(argc));
}
tweeter and streamer both contain while(1){...} with no break — they're meant to run only as pthread bodies. They're declared with old-style empty-paren () rather than (void), so MainGen's "zero visible params → call directly" logic doesn't realize they're unrelated thread entry points (it correctly skips a third one, user(void *i), because void* params aren't synthesizable — that's the only reason this didn't also happen there). The result: main() never returns, original_main's actual pthread_create calls never run, and the file's expected_verdict: true for termination.prp is essentially guaranteed to be wrong for any sound analysis.

Minor: ~6 of the 67 .yml files have properties: [] — that's a deliberate fallback in Verifier::selectProperties when a file trips none of the reach_error/loop/overflow/memsafety triggers, not a bug, but those benchmarks assert nothing and are dead weight in a concurrency-focused set.

Root cause for both real bugs is the same class of gap: nothing in the pipeline currently recognizes "this function's address is taken and passed to pthread_create" as a reason to protect its body from filter-removal or exclude it from MainGen's direct-call synthesis. Want me to look at what a fix would take (e.g., have filter/transform track functions whose address is taken as a callback and treat them specially), or just flag this for now?
