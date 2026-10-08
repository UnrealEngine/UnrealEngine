# stb_preprocess

A fast, self-contained C preprocessor written in plain C in the stb library style. Unreal
Engine's `ShaderPreprocessor` module uses it to preprocess HLSL shader source. It is being open-sourced
to provide a shader compiler independent preprocessor which can be customized and slotted into existing
shader compilation pipelines with minimal effort.

It handles the standard C preprocessor language: `#include`, `#define`/`#undef` (object-like,
function-like and variadic macros, with `#` and `##`), `#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif`,
`#line`, `#error` and `#warning`. It also provides `__FILE__`, `__LINE__`, `__COUNTER__` and `defined`.
The output is a single expanded string with `#line` markers, so later diagnostics can be mapped
back to the original files. Comments outside directives are copied to the output unchanged, and
macros are not expanded inside them. Compilation phases such as replacing comments by whitespace or
processing line continuations are intentionally _not_ included here. The preprocessor tries to be
functional even if those steps are not performed. For example line continuations inside macro
definitions are supported, but esoteric uses (such as line continuations in the middle of keywords)
are not.

Main design points:

- **Speed.** The scanner is a table-driven state machine. When built for SSE 4.2 it uses it to skip quickly
  over text that cannot contain macros or directives. A bloom filter screens identifiers before
  the macro hash table is checked. Include guards and `#pragma once` are detected, so a file is
  never re-read once it is known to be guarded.
- **No file system access.** All file loading and `#include` path resolution goes through
  callbacks you supply. This lets the host serve files from memory, caches or virtual paths.
- **Diagnostics, not aborts.** Errors in the source text become entries in a diagnostic array.
  You can raise or lower the severity of each diagnostic code.
- **Recursion limits.** Include nesting and macro expansion nesting are both capped so self-including
  headers or runaway macros produce an error instead of a stack overflow.

## Files

| File | Purpose |
|------|---------|
| `preprocessor.h` / `preprocessor.c` | The preprocessor itself; `preprocessor.h` is the public API. |
| `cond_expr.h` / `cond_expr.c` | Evaluates integer constant expressions for `#if` / `#elif`. |
| `stb_ds.h` / `stb_ds.c` | Dynamic arrays and hash maps (a modified version of `stb_ds`). The returned output string and diagnostic arrays are `stb_ds` arrays. |
| `stb_alloc.h` / `stb_alloc.c` | A simple arena allocator (`stb_arena`), used for macro definitions. |
| `stb_common.h` | Shared configuration hooks for memory allocation and asserts. |
| `extras/demo/` | A small command line program showing the public API; see [Demo](#demo). |
| `extras/tests/` | A self-contained test suite; see [Tests](#tests). |
| `extras/bench/` | A benchmark that preprocesses a list of files; see [Benchmark](#benchmark). |

## Building

The library is plain C with no external dependencies. Compile the four `.c` files into your
project:

```
preprocessor.c  cond_expr.c  stb_ds.c  stb_alloc.c
```

Unlike the original single-header stb libraries, `stb_ds` and `stb_alloc` each have their own
`.c` file. You do not need to define `STB_DS_IMPLEMENTATION` or `STB_ALLOC_IMPLEMENTATION` in your
own code.

The headers wrap their declarations in `extern "C"` when compiled as C++, so they can be included
from C++ directly.

### Configuration

All configuration goes through `stb_common.h`. The simplest approach is to define `STB_CONFIG`
as the path of a header you write, which is then included before the defaults are applied.
For example:

```
cc -DSTB_CONFIG="MyStbConfig.h" ...
```

That header can define:

| Macro(s) | Purpose | Default |
|----------|---------|---------|
| `STB_COMMON_MALLOC`, `STB_COMMON_REALLOC`, `STB_COMMON_FREE`, `STB_COMMON_STRDUP` | Memory allocation. Define all four or none. | `malloc` / `realloc` / `free` / `strdup` |
| `STB_COMMON_ASSERT(expr)`, `STB_COMMON_ASSERTF(expr, fmt, ...)` | Assert handling for internal invariants. Define both or neither. | `<assert.h>`; the format string is discarded |
| `STB_LCG_NEXT()` | Returns a `size_t` seed for `stb_ds` hash maps. | A fixed seed |

The fixed default seed is deterministic and thread safe. If the input could be adversarial
(crafted to cause hash collisions), define `STB_LCG_NEXT()` to return random values instead.

Asserts only catch programming errors in the host or library, such as a malformed predefined
macro string. They are never triggered by problems in the source being preprocessed, which are
reported as diagnostics instead.

### Platform notes

- The preprocessor uses **SSE 4.2** when the compiler targets it, and a scalar fallback otherwise.
  For compilers that are not included in the automatic detection, you can define `PREPROCESSOR_USE_SSE4_2` to `1`,
  either on the command line or in the `STB_CONFIG` header. Define it to `0` to force the scalar
  code. With gcc and clang the instructions must also be enabled, or the intrinsics won't compile.
- Because of the SSE reads, **every text buffer passed into the preprocessor must be readable for
  15 bytes past its NUL terminator.** This covers file contents returned from the load callback and
  substitution text returned from custom macro callbacks. Zero-filling a 16-byte tail after the
  text is the easy way to meet this requirement.

## API

Everything below is declared in `preprocessor.h` unless noted otherwise.

### Initialization

```c
void init_preprocessor(
    loadfile_callback_func         load_callback,
    freefile_callback_func         free_callback,
    resolveinclude_callback_func   resolve_callback,
    custommacro_begin_callback_func custommacro_begin_callback,
    custommacro_end_callback_func   custommacro_end_callback);
```

Call this once, before any call to `preprocess_file`. It builds the global scanner tables and
stores the callbacks, which are shared by every later call.

The callbacks:

```c
// Return the contents of 'filename' (NUL-terminated, plus 15 bytes of readable padding) and set
// *out_length to the text length. Return NULL if the file can't be loaded.
typedef const char* (*loadfile_callback_func)(const char* filename, void* custom_context, size_t* out_length);

// Release a buffer previously returned by the load callback. Always called for every successful load.
typedef void (*freefile_callback_func)(const char* filename, const char* loaded_file, void* custom_context);

// Resolve the path written in an #include (not NUL-terminated; 'path_len' characters) relative to
// 'parent', the path of the including file. Return NULL if not found. The returned string is used
// as the file's identity (for #pragma once, include guards, __FILE__ and diagnostics) and must
// stay valid until preprocess_file returns.
typedef const char* (*resolveinclude_callback_func)(const char* path, unsigned int path_len, const char* parent, void* custom_context);

// Custom macro hooks; see "Custom macros" below.
typedef const char* (*custommacro_begin_callback_func)(const char* original_text, void* custom_context);
typedef void (*custommacro_end_callback_func)(const char* original_text, void* custom_context, const char* substitution_text);
```

`custom_context` is the pointer you pass to `preprocess_file`, handed back unchanged to each
callback. Use it to carry per-invocation state.

### Preprocessing a file

```c
char* preprocess_file(
    const char* filename,
    void* custom_context,
    struct macro_definition** predefined_macros,
    int num_predefined_macros,
    pp_diagnostic** pd,
    int* num_pd,
    char* output_inlinebuffer,
    size_t output_inlinebuffersize);
```

- `filename` is passed straight to the load callback to fetch the root file.
- `predefined_macros` is an array of macros created with `pp_define` or `pp_define_custom_macro`.
  `NULL` entries are skipped.
- On return, `*pd` / `*num_pd` hold the diagnostics produced. `*pd` is `NULL` if there were none.
- `output_inlinebuffer` / `output_inlinebuffersize` optionally supply a caller-owned buffer for the
  output, which avoids heap allocations for typical file sizes. If the output outgrows it, the
  output moves to the heap automatically. Pass `NULL` to always use the heap.

The return value is the preprocessed text, NUL-terminated. It is an `stb_ds` array, so its
length is available as described below. It is `NULL` if the root file couldn't be loaded or a
fatal error stopped processing. Even when output is returned, check the diagnostics for
`PP_RESULT_MODE_error` entries before using it.

When you are done, free both the output and the diagnostics with one call:

```c
void preprocessor_file_free(char* text, pp_diagnostic* pd);
```

Either argument may be `NULL`.

### Working with the output

```c
int   preprocessor_file_size(char* text);      // length including the NUL terminator
int   preprocessor_file_capacity(char* text);  // allocated capacity
char* preprocessor_file_append(char* text, const char* appended_text, int appended_text_len);
```

`preprocessor_file_append` adds text to the end of the output, usually into slack capacity that
is already allocated. Use the returned pointer afterwards, because the buffer may move.

### Defining macros

```c
struct macro_definition* pp_define(struct stb_arena* a, const char* def);
```

Creates a predefined macro from a string written as the body of a `#define` line, for example
`"FOO 1"`, `"EMPTY"` or `"MAX(a,b) ((a)>(b)?(a):(b))"`. The definition is allocated from the
arena `a` (see `stb_alloc.h`). The arena must outlive every `preprocess_file` call that uses
the definition. Free it with `stb_arena_free`. A malformed definition string triggers
`STB_COMMON_ASSERTF`, because it is a host-side mistake rather than a shader author's.

**Create these definitions for each `preprocess_file` call; don't reuse them in a later call.**
Despite the name, `pp_define` doesn't mark its definitions as protected the way the built-in
macros are. The source can `#undef` or redefine them, and at the end of each call the library frees
the expansion of any function-like definition, so using one in a second call crashes. You must build
definitions in an arena per call to avoid this. See [Known issues](#known-issues).

```c
struct macro_definition* pp_define_custom_macro(struct stb_arena* a, const char* identifier,
                                                unsigned char preprocess_args_first);
```

Registers `identifier` as a custom macro, whose expansion is produced by the custom macro
callbacks. The `identifier` string is referenced, not copied, so it must stay alive as long as the
definition is in use. Custom macro definitions are protected from `#undef` and can be reused
across calls.

### Custom macros

For macros that want to perform more complex operations, the preprocessor allows custom callbacks.
For example, these could be used to handle strings in shader languages that don't otherwise support
them, or to implement shader assert macros. In general, it is a way for your own code to receive
the input arguments and handle them prior to compilation, giving you a chance to generate specifically
crafted results for your own use case, adapting to the target language compiler than will eventually
consume the code, rather than needing to write your own shader compiler.

When the preprocessor finds a use of a custom macro, it:

1. Collects the macro invocation text (identifier plus parenthesized arguments, with line-splice
   backslashes removed). If `preprocess_args_first` was set, it macro-expands the arguments first.
2. Calls `custommacro_begin(original_text, custom_context)`. The callback returns the substitution
   text, which must satisfy the 15-byte padding rule.
3. Preprocesses the substitution text like ordinary source. While this happens, the custom macro is
   disabled, so it never recurses into itself.
4. Calls `custommacro_end(original_text, custom_context, substitution_text)`, so you can free a
   dynamically allocated substitution or clear any state set in step 2.

Because the macro cannot nest inside itself, a single static buffer per custom macro is enough for
the substitution text. Returning `original_text` unchanged is valid: since the macro is disabled,
the text is then copied to the output as-is. Use this when the callback only needs to observe the
invocation or set state.

When the callback echoes `original_text` for a macro registered with `preprocess_args_first`,
`custommacro_end` may receive a different pointer as `substitution_text` from the one `begin`
returned. Decide whether to free a substitution from your own state, not by comparing it with
`original_text`.

### Diagnostics

```c
typedef struct { char* filename; int line_number; int column; } pp_where;

typedef struct
{
    char*     message;          // formatted, human-readable text
    int       diagnostic_code;  // a PP_RESULT_* value
    int       error_level;      // a PP_RESULT_MODE_* value
    pp_where* where;            // stb_ds array of locations, or NULL
} pp_diagnostic;
```

`where[0]` is the location of the problem. Any further entries trace back through the enclosing
contexts, innermost first, such as the files that included it (`arrlen(where)` gives the count).
Some entries have a `NULL` filename and carry no location, including the last one, which stands
for the top-level context. Skip those when printing. `column` is currently always 0.

`error_level` is one of:

| Mode | Meaning |
|------|---------|
| `PP_RESULT_MODE_error` | An error. The output should not be used. |
| `PP_RESULT_MODE_warning` | A warning. |
| `PP_RESULT_MODE_supplementary` | Extra information for the previous diagnostic, e.g. "Location of #if" after an unterminated conditional. |
| `PP_RESULT_MODE_no_warning` | Informational. `#pragma message("...")` produces these, with `diagnostic_code == PP_RESULT_ok` and `where == NULL`. |

`PP_RESULT_*` codes below `PP_RESULT_ERROR` are warnings by default. Codes above it are errors.
To override the severity of a code:

```c
void pp_set_warning_mode(int result_code, int result_mode);
```

For example, you may want to allow `#` in the middle of a line (needed for HLSL `1.#INF` constants and for `#pragma` inside
macros) with:

```c
pp_set_warning_mode(PP_RESULT_directive_not_at_start_of_line, PP_RESULT_MODE_no_warning);
```

`PP_RESULT_MODE_warning_fast` makes a diagnostic a warning but skips extra work such as
"did you mean ...?" suggestions for misspelled directives.

### Pragmas

- `#pragma once` is handled internally.
- `#pragma message("text")` becomes a `PP_RESULT_MODE_no_warning` diagnostic with the text.
  It is not copied to the output.
- `#pragma pack(...)` is macro-expanded, then copied to the output.
- `#pragma push_macro` / `pop_macro` are accepted but currently do nothing.
- All other pragmas are copied to the output unchanged, for the downstream compiler to handle.

### Utilities

```c
// xxhash32-style hash of 'len' bytes
unsigned int preprocessor_hash(const char* data, size_t len);
```

`cond_expr.h` exposes the `#if` expression evaluator on its own.
`evaluate_integer_constant_expression` and `evaluate_integer_constant_expression_as_condition`
take a NUL-terminated, already macro-expanded expression and report failures through
`CE_RESULT_*` codes.

## Demo

`extras/demo/pp_demo.c` is a small, self-contained command line program built on the public API:

```
pp_demo [-Dname[=value]]... [-Idir]... file
```

It writes the preprocessed `file` to stdout and the diagnostics to stderr. It shows:

- `init_preprocessor` with real callbacks: loading files with the required padding, resolving
  `#include` relative to the including file and then the `-I` directories, and keeping resolved
  paths alive in an arena passed through `custom_context`.
- `pp_define` for `-D` options, and `pp_define_custom_macro` for `UPPER(text)`. That custom macro
  allocates its substitution in the begin callback and frees it in the end callback. Its arguments
  are macro-expanded first.
- `pp_set_warning_mode`, used to report `#undef` of an undefined macro as a warning.
- `preprocess_file` with a caller-supplied inline output buffer.
- Printing diagnostics, including `#pragma message` and the include chain.
- `preprocessor_file_append`, `preprocessor_file_size`, `preprocessor_file_capacity`,
  `preprocessor_hash` and `preprocessor_file_free`.

Build it from the `extras/demo` directory. It uses the default configuration:

```
clang -O2 -msse4.2 -I../.. pp_demo.c ../../preprocessor.c ../../cond_expr.c ../../stb_ds.c ../../stb_alloc.c -o pp_demo
cl /O2 /I..\.. pp_demo.c ..\..\preprocessor.c ..\..\cond_expr.c ..\..\stb_ds.c ..\..\stb_alloc.c
```

Then run it on the sample, which uses most of the supported features:

```
pp_demo -DQUALITY=2 sample.hlsl
```

## Tests

`extras/tests/pp_tests.c` is a self-contained test suite with no dependencies beyond the C runtime. Every
test runs from in-memory strings, served through an in-memory file system so includes are covered
too. The tests cover `#if` expression evaluation, every directive, macro expansion (including
self-reference, `#`, `##` and variadic macros), line tracking, includes, diagnostics and warning
modes, predefined and custom macros, and the output buffer API.

The test file compiles the library sources into itself, so it builds with one command from the
`extras/tests` directory:

```
clang -O2 -msse4.2 pp_tests.c -o pp_tests
cl /O2 pp_tests.c
```

Run `pp_tests` to run everything, or `pp_tests <substring>` to run only the tests whose names
contain it. Failed checks are reported on stderr with the output and diagnostics of the run that
failed. The pass/fail counts go to stdout, and the exit code is 0 only if every test passed.

The library's asserts are routed to the harness, so a test can expect one (for example, a malformed
`pp_define`), and an unexpected one fails the test instead of aborting the run. The load callback
copies each source into an exactly sized, padded allocation, so building with
`-fsanitize=address` also catches reads past the required padding.

Tests registered with `PP_KNOWN_ISSUE` describe correct behavior for bugs that haven't been fixed.
They run silently, are counted separately and don't affect the exit code. If one starts passing, the
harness says so, and it should move to the regular tests.

### Running the tests from another test framework

`pp_tests.c` can also be `#include`d into a C++ test framework that already defines a `CHECK`
macro. This is so that you can incorporate the library's unit tests into your own application's
unit tests. To do so, include pp_test.c from your application, making sure that the `CHECK` macro
is defined first.

- The library sources aren't compiled in; the includer links against its own build of the library.
- Every `CHECK` reports to the framework. So each `CHECK` in `pp_tests.c` must also be a valid
  Catch2 assertion: wrap expressions using `&&` or `||` in an extra pair of parentheses, and never
  use a `CHECK` as a value.
- There's no `main`. The includer:
  - installs `test_load`, `test_free`, `test_resolve`, `test_custom_begin` and `test_custom_end` as
    the preprocessor callbacks,
  - runs the entries of `pp_tests_list` with `pp_tests_run`,
  - defines `pp_tests_expect_asserts_begin` / `pp_tests_expect_asserts_end`, which count the
    library asserts a test expects.

## Benchmark

`extras/bench/pp_bench.c` measures preprocessing speed on the files given on its command line. It
has no dependencies beyond the C runtime and the operating system's high-resolution timer.

```
pp_bench [-n runs] [-I dir]... [-D name[=value]]... [-k] file...
```

| Option | Meaning |
|--------|---------|
| `-n runs` | Number of timed runs (default 200). Each run preprocesses every file once. |
| `-I dir` | Directory to search for includes, after the including file's directory. May be repeated. |
| `-D def` | Predefined macro, as `NAME` or `NAME=VALUE`. May be repeated. |
| `-k` | Keep comments. By default they are stripped while loading, as Unreal does. |

Each file is preprocessed with its own `preprocess_file` call, and each call is timed. A few
untimed warm-up runs come first:
- **No file I/O in the timings.** Every file, including those reached through `#include`, is loaded
  into memory the first time it's needed, during the warm-up. Include lookups are cached, including
  failed ones, so timed runs never touch the disk.
- **Unresolved includes are served empty.** An include that can't be found relative to the
  including file or in an `-I` directory, such as `<stdio.h>`, resolves to an empty file, so the
  output doesn't depend on the machine's headers. The report says how many there were.
- **Comments.** Stripping them matches Unreal's input. It also avoids a known issue in SSE 4.2 builds
  with comments in skipped `#if` blocks, which `-k` exposes.
- **Defines.** `-D` definitions are recreated outside the timed region before each call, because
  definitions from `pp_define` can't be reused across calls (another known issue).

The report gives the input and output sizes, the minimum, maximum and average time per run, and the
output throughput in MB/s (10^6 bytes) for the average and the best run. With more than one file, it
also lists each file's output size, its minimum and average time, and its average throughput.

Build it from the `extras/bench` directory:

```
clang -O2 -msse4.2 -I../.. pp_bench.c ../../preprocessor.c ../../cond_expr.c ../../stb_ds.c ../../stb_alloc.c -o pp_bench
cl /O2 /arch:SSE4.2 /DPREPROCESSOR_USE_SSE4_2=1 /I..\.. pp_bench.c ..\..\preprocessor.c ..\..\cond_expr.c ..\..\stb_ds.c ..\..\stb_alloc.c
```

Then run it on the library's own source from the `extras/bench` directory:

```
pp_bench ../../preprocessor.c ../../cond_expr.c ../../stb_ds.c ../../stb_alloc.c
```

## Known issues

These are covered by `PP_KNOWN_ISSUE` tests in `extras/tests/pp_tests.c`:

- In SSE 4.2 builds, comments aren't recognized inside skipped `#if` blocks, so a lone `'` or `"`
  in a comment there (such as an apostrophe in "don't") is taken as the start of a literal and hides
  the closing `#endif`. The scalar code handles this correctly, so this test only counts as a known
  issue in SSE 4.2 builds. Unreal isn't affected because it strips comments first.
- `pp_define` definitions aren't protected from `#undef`, and a function-like one is freed at the
  end of each `preprocess_file` call, so reusing it in a later call crashes.
- When a custom macro handler echoes its input, `custommacro_end` can receive an internal buffer as
  `substitution_text` instead of the pointer the handler returned.

## Usage guidelines

- **Threading.** `init_preprocessor` and `pp_set_warning_mode` change global state. Call them
  once at startup, before any preprocessing. After that, `preprocess_file` can run on several
  threads at once, as long as your callbacks are thread-safe and each call uses its own output
  inline buffer. Definitions from `pp_define` must not be shared between calls, let alone threads.
- **Padding.** Every buffer the library reads from you (loaded files and custom macro
  substitutions) must have 15 readable bytes past its NUL terminator. Missing padding causes
  sporadic out-of-bounds reads on x64 rather than a clean failure.
- **Include identity.** The resolve callback's return value is how the preprocessor identifies a
  file. Return the same canonical string for the same file, or `#pragma once` and include-guard
  skipping won't recognize it.
- **Check for errors, not just `NULL`.** A non-`NULL` result can still have error diagnostics.
  Scan `pd` for `PP_RESULT_MODE_error` before using the output.
- **Always free.** Call `preprocessor_file_free` after every `preprocess_file` call, even when it
  returns `NULL`, because diagnostics may still have been allocated.
- **Arena lifetime.** Macros from `pp_define` / `pp_define_custom_macro` live in your arena. Keep
  the arena alive until every `preprocess_file` call using them has returned. Create `pp_define`
  definitions afresh for each call.
- **Third-party style.** This directory follows its own stb-derived C conventions rather than the
  Unreal coding standard. Keep changes consistent with the surrounding code.
