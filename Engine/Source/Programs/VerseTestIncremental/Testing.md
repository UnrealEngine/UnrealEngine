# Testing VerseTestIncremental

The tests are the `.versetest` files of the mainline runner, in `Engine/Source/Programs/VerseTestScriptCmd/Tests`. The host runs them in four ways:

| Command | What runs | What it checks |
| --- | --- | --- |
| `test <path>` | The Legacy runner, through semantic analysis and IR generation | The Legacy copy still behaves as mainline does |
| `test -parse <path>` | The Legacy runner, ended before semantic analysis | The parser asserts alone |
| `testcompare <path>` | `test -parse`, then the same files through the queries | The queries agree with Legacy on every parser assert |
| `testcompare -sema <path>` | `test`, then the same files through the queries | The same, and how many `assert_semantic_error` asserts pass through the queries |

The parser asserts are `assert_valid_syntax`, `assert_syntax_error` and `assert_roundtrip`. Nothing is executed by any of the three: the host has no VM.

## Build

From the workspace root:

```
Engine\Build\BatchFiles\Build.bat VerseTestIncremental Win64 Development -WaitMutex
```

Before a change is submitted, also build without unity files and with each header compiled alone, as the presubmit does:

```
Engine\Build\BatchFiles\Build.bat VerseTestIncremental Win64 Development -WaitMutex -DisableUnity -IncludeHeaders
```

## Run

The first argument is the project to open and `-run` takes the commands, separated by `;`. The tests compile against the packages of the `VerseTestScript` test project, so that is the project to open. Run from the workspace root:

```
Engine\Binaries\Win64\VerseTestIncremental.exe VerseTestScript -run="test Engine/Source/Programs/VerseTestScriptCmd/Tests"
Engine\Binaries\Win64\VerseTestIncremental.exe VerseTestScript -run="test -parse Engine/Source/Programs/VerseTestScriptCmd/Tests"
Engine\Binaries\Win64\VerseTestIncremental.exe VerseTestScript -run="testcompare Engine/Source/Programs/VerseTestScriptCmd/Tests"
Engine\Binaries\Win64\VerseTestIncremental.exe VerseTestScript -run="testcompare -sema Engine/Source/Programs/VerseTestScriptCmd/Tests"
```

- `<path>` is one `.versetest` file or a directory, searched recursively. A relative path is looked for under `TestProjects`, the workspace root and the launch directory.
- Without `-run` the host is interactive: `open VerseTestScript`, then the same commands. `help` lists them.
- The exit code is 0 if everything passed and 1 if not. Read the exit code of the host itself: a pipe hides it. A failed `check` prints `Assertion failed:` with its message and a callstack on stdout, and the exit code is 3.

## What a passing run looks like

On the 946 files, as of 2026-12-04:

- `test`: 0 errors, about 90 seconds. Asserts executed: 2098 `assert_valid`, 453 `assert_valid_syntax`, 337 `assert_syntax_error`, 4179 `assert_semantic_error`, 0 `assert_ir_error`, 383 `assert_roundtrip`. Every `assert_ir_error` is inside `bp_vm_only{}` or `verse_vm_todo{}`.
- `test -parse`: 0 errors. 453, 337 and 383 of the parser asserts; the other asserts are counted as not run.
- `testcompare`: about 36 seconds. It ends with

  ```
  Queries: 1173 asserts from 946 files, 0 failed.
  0 differences between Legacy and the queries.
  ```

`testcompare -results=<file> <path>` also writes what every assert did to `<file>`, as tab-separated lines:

- `F`, then the script's path. One per script, before its asserts.
- `A`, then the macro, row, column, the Legacy result, the query result, and whether the two agree. A result is `1` passed, `0` failed or `-` not run on that side.

`testcompare` fails if an assert fails on the query side or if the two sides differ. A difference is listed with the file, position and macro, then each side's result: passed or failed, the glitches with code, range and message, and the text a roundtrip printed. Scripts whose own glitches differ are listed too.

## The semantic asserts through the queries

`testcompare -sema <path>` runs the Legacy runner as `test` does, so through semantic analysis, and the queries run each `assert_semantic_error` as well as the parser asserts.

- The body of an assert is analyzed as the Legacy runner analyzes it: as the one snippet of a package of its own, beside the built-in package of the open project, or beside all of its packages for `<depends_on_library>`.
- An assert passes if the queries report the codes it expects, in any order. It is counted as passing only if the glitches are also those Legacy has: code, range and message, in any order.
- Not run by the queries, and so not passing: an assert whose body has a `vpackage`, `vmodule`, `snippet` or `script` macro, and one inside `toggle_compile_features`.
- The parser asserts are compared as without `-sema`. The scripts' own glitches are not: Legacy's are then those of the whole build.

It prints a line for each script that has semantic asserts, then the total. For a single script it also lists each assert that does not pass, with the glitches of both sides. On the 946 files, as of 2026-12-04, in about 100 seconds:

```
Queries: 1173 asserts from 946 files, 0 failed.
0 differences between Legacy and the queries.
assert_semantic_error: 22 of 4179 pass through the queries with the glitches Legacy has, 863 not run by the queries.
```

The exit code is 1 until every semantic assert passes. The parser comparison is right if the first two lines are as above.

`Scripts/TestMatrix.py` runs `testcompare -sema -results=<file>` and makes the test matrix page for Leela from the results. With `LEELA_API_TOKEN` set it posts the page; without it, it writes the page and its images to `--out`.

## Semantic analysis through the queries

`TestProjects/SemaCorpus` has every form of code the queries analyze today. `semacompare` lists each fact the queries find of its data definitions and functions, and of the built-in definitions of a module, next to what the Legacy compiler finds:

```
Engine\Binaries\Win64\VerseTestIncremental.exe SemaCorpus -run="legacybuild;semacompare Main"
```

A passing run, as of 2026-12-09: exit code 0, `SUCCEEDED: 0 errors` from `legacybuild`, no `legacy only`, `queries only` or `not handled` line, and the last line

```
2304 of 2304 Legacy facts are the same, 0 are only from the queries
```

`semacompare` does not fail the host on a difference, so read that line. `DoSemaWork.md` has how the corpus grows and what to run before a change to semantic analysis is submitted.

## What is not tested

- Through the queries, only the parser asserts and `assert_semantic_error`. `assert_valid` is not run: the queries report nothing for code they do not analyze yet, so it would pass for no reason.
- Asserts inside `toggle_compile_features` are not run on the query side, nor is the locus validation Legacy applies to each parsed snippet, nor its errors for a malformed test macro.
- BPVM. The host targets the Verse VM only: its target sets `bUseVerseBPVM = false`, which is what the Legacy copy compiles for, and the queries filter for the Verse VM. Code under `bp_vm_only{}` and `verse_vm_todo{}` is filtered out on both sides.
- `test` does not run the asserts under `toggle_compile_features` with `ExportMetadata`.

## After a sync

The Legacy copies go stale when mainline changes. `LegacyMaintenance.md` has the steps that bring them level, and the counts to compare with the mainline runner's.
