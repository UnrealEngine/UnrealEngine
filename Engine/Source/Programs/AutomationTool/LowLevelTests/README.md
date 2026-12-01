# LowLevelTests

UAT commands for building, running, and measuring coverage of Low Level Tests (Catch2-based C++ tests).

## RunLowLevelTests

Builds/deploys a Low Level Test target's build and runs it via Gauntlet.

```
RunUAT RunLowLevelTests -testapp=<TestApp> -build=<path-to-build-dir> [options]
```

Key arguments:
- `-testapp=<TestApp>` (required) - the test project name, e.g. `MassTests`, `CoreTests`.
- `-build=<path>` (required) - path to the built executable + resources directory.
- `-platform=<Platform>` - defaults to the host platform.
- `-configuration=<Configuration>` - defaults to `Development`.
- `-testnames=<Name>` (repeatable) - run only these specific Catch2 test names.
- `-tags=<Tags>` - Catch2 tag filter.
- `-reporttype=<Type>` - Catch2 reporter (e.g. `xml`, `console`).
- `-timeout=<seconds>` - per-test timeout.
- `-extra-args=<args>` - extra args passed straight through to the test executable.
- `-codecoverage` - instruments the run and merges a coverage report afterwards.
- `-coveragereporttype=<Type>` - report type for `-codecoverage` (`html`/`lcov`/`both`/`none`, default `html`).
- `-device=<Device>` - target a specific device instead of a local one.
- `-containerized` - run under Docker (used for Linux targets on non-Linux hosts).
- `-clean` - delete the temp dir after the run.

The command only parses and checks its command line: `LowLevelTestRunner` (`LowLevelTestRunner.cs`) does the run. C# callers, such as C# BuildGraph graphs, call it with typed options instead of building a command line:

```csharp
LowLevelTestRunResult Result = LowLevelTestRunner.Run(new LowLevelTestRunOptions
{
	TestApp = "FoundationTests",
	Build = DirectoryReference.Combine(Unreal.RootDirectory, "Engine", "Binaries", "Win64", "FoundationTests"),
	Platform = UnrealTargetPlatform.Win64,
	HordeTestDataKey = "Foundation Tests - Incremental",
	ReportType = "console",
	Tags = "~[Slow]~[Perf]~[.]",
	Timeout = 5,
	Telemetry = true,
});
```

It runs in the calling process. Gauntlet keeps process-wide state (its global parameters, the device pool, the Horde summaries, written once per process), so make one run per process, as a BuildGraph node does.

### ListLowLevelTests

Lists tests or modules out of a built test executable, without running them.

```
RunUAT ListLowLevelTests -Build=<path-to-exe-or-dir> [-List=Tests|Modules] [-OutputFile=<path>]
```

- `-List=Tests` (default) - prints each Catch2 test name.
- `-List=Modules` - parses verbose Catch2 output to list the modules exercised by the binary's tests.
- `-OutputFile=<path>` - also writes the result there (for BuildGraph's `<ReadFile>`).

## Coverage

Commands under `Coverage/Commands/` for generating, merging, and selecting Low Level Test coverage. Shared logic lives in `Coverage/Core/`.

### GenerateFullCoverage

Generates a full lcov coverage report for a target by building and running it once per module (instead of once with every module linked in), so coverage can be attributed per module. Feeds `module-coverage-index.json` and the nightly `coverage.lcov` used by the other coverage commands.

```
RunUAT GenerateFullCoverage -TargetNameFinal=<built-binary-name> [-Implicit]
  -Platform=Win64 -Configuration=Development -BinaryRelativePath=<path> [-MethodOnly]
  [-BuildTimeoutMinutes=30] [-TestTimeoutMinutes=20] [-ToolTimeoutMinutes=15]
  [-ArchiveToP4] [-Submit]
```

- `-TargetNameFinal` (required) - the built binary's directory/exe name, e.g. `MassTests`, `UnrealEditorTests`.
- `-Implicit` - pass if the target builds as `<TargetName>Tests` rather than under its own name.
- `-Platform`/`-Configuration`/`-BinaryRelativePath` (required) - where to find/build the binary.
- `-MethodOnly` - generate method-only (not line-level) coverage.
- `-ArchiveToP4` - also writes `coverage.lcov` to Perforce (Horde artifact is the primary distribution path otherwise); `-Submit` submits it, otherwise it's left open for edit.

Falls back to a module's last cached build (via `ModuleCoverageCache`) if that module fails to build/run/produce a `.profraw`.

### MergeCoverage

Merges `.profraw`/`.profdata` + instrumented test executables from one or more builds into a single report.

```
RunUAT MergeCoverage -Binary=<path-to-exe-or-profraw-dir> [-Binary=... repeated] -OutputDir=<dir>
  [-ReportType=html|lcov|both|none] [-MethodOnly] [-ToolTimeoutMinutes=15]
```

- `-Binary=<path>` (required, repeatable) - an exe or a directory containing one, plus its coverage data.
- `-OutputDir=<dir>` (required) - where to write the merged report.
- `-MethodOnly` - pass if every `-Binary` was built with `-CodeCoverageMethodOnly`.

### FetchCoverageLcov

Downloads a target's `coverage.lcov` (+ `.meta.json` + `module-coverage-index.json`) from its Horde artifact into a local directory, so `CheckCoverage`/`SelectCoverageModules` have something to point `-Lcov=`/`-ModuleCoverageIndex=` at without a P4-archived copy.

```
RunUAT FetchCoverageLcov -Target=<TargetNameFinal> [-Stream=<streamId>] [-OutputDir=<dir>] [-Force]
```

- `-Target=<TargetNameFinal>` (required) - the target whose coverage to fetch, e.g. `UnrealEditorTests`.
- `-Stream=<streamId>` - defaults to `UE_HORDE_STREAMID` (set in a Horde job step), else is derived from the current P4 stream.
- `-OutputDir=<dir>` - defaults to a fixed per-target directory under `Engine/Saved`.
- `-Force` - refetch even if a locally-cached copy already matches the latest artifact.

### CheckCoverage

Checks whether a Perforce changelist's added/modified C++ lines are covered by an existing lcov report.

```
RunUAT CheckCoverage -CL=<changelist> -Lcov=<path-to-coverage.lcov> [-OutputFile=<path>]
```

- `-CL=<changelist>` (required) - the changelist to diff.
- `-Lcov=<path>` (required) - an lcov report, e.g. from `MergeCoverage -ReportType=lcov` or `FetchCoverageLcov`.
- `-OutputFile=<path>` - also writes the JSON report there.

Reports per-module whether its own `Tests/` sources appear covered, since a plain lcov has no per-test attribution.

### SelectCoverageModules

Given a P4 changelist, picks which Low Level Test modules to run to cover its diff, and reports lines/functions the diff touches that no test covers.

```
RunUAT SelectCoverageModules -CL=<changelist> -Lcov=<path-to-coverage.lcov>
  [-ModuleCoverageIndex=<path-to-module-coverage-index.json>] [-OutputFile=<path>]
```

- `-CL=<changelist>` (required) - the changelist to diff.
- `-Lcov=<path>` (required) - an lcov report.
- `-ModuleCoverageIndex=<path>` - a `module-coverage-index.json` (from `GenerateFullCoverage`/`FetchCoverageLcov`); without it, only each changed file's owning module is selected.
- `-OutputFile=<path>` - also writes the JSON report there.

Output:
- `modulesTouched` - modules that could be affected by the diff (owning module + any module the index shows actually executing a touched function). Not necessarily what gets run - see `RunSelectedCoverageTests`' `-NarrowToTests`.
- `testsToRun` - every test that executed one of the diff's changed functions, paired with its owning module(s). Only populated if the index carries per-test attribution (method-only coverage builds).
- `coverageGaps` - changed lines with no covering test, grouped by function, each with a suggested test file location.

### RunSelectedCoverageTests

Pre-submit gate: fetches the nightly `coverage.lcov` for `-CoverageTarget`, diffs `-CL` against it to get `modulesTouched`, then builds and runs `-RunTarget` filtered to just those modules.

```
RunUAT RunSelectedCoverageTests -CL=<changelist> [-CoverageTarget=UnrealEditorTests]
  [-RunTarget=<implicit test Target.cs name>] [-Stream=<streamId>] [-OutputDir=<dir>] [-Force]
  [-RequireStreamContains=Fortnite/Main] [-ModuleCoverageIndex=<path>]
  [-BuildTimeoutMinutes=30] [-TestTimeoutMinutes=20] [-NarrowToTests]
```

- `-CL=<changelist>` (required) - the changelist to diff.
- `-CoverageTarget` - the built binary name the nightly coverage was captured under (default `UnrealEditorTests`).
- `-RunTarget` - the underlying `Target.cs` name to build/run; defaults to `-CoverageTarget` minus a trailing `Tests`.
- `-RequireStreamContains` - gates the whole command to one stream (only `Fortnite/Main` has nightly coverage today); not matching is a silent no-op success. Pass an empty string to disable.
- `-NarrowToTests` (opt-in) - narrows both the tests run and the module scope down to `testsToRun`'s own modules, instead of running every test in each touched module. Off by default since per-test attribution is newer, less-proven than module attribution. Falls back to the whole touched module(s) if the index has no per-test attribution, or none matches this CL.

Always builds/runs Win64.

## How it fits together

### 1. Generation

`GenerateFullCoverage` builds and runs the target **once per module** (`-SelectModules=<Module>`), not once with everything linked in - this is the only way an lcov merge can attribute a function to the module(s) that actually executed it, rather than just "some test in this one giant binary touched it". Each module's run produces its own `.profraw`; `MergeCoverage` folds all of them into one `coverage.lcov` plus `module-coverage-index.json` (file/function -> covering module(s)/test(s)). `-MethodOnly` builds instrument at function granularity only (smaller/faster) instead of per-line - **per-test attribution requires this**, see below.

### 2. The per-test sidecar

lcov alone has no concept of "which test ran this" - it's a merged, whole-run snapshot. `EventListener.cpp`'s `FEventListener` fills that gap: it reads the process's live LLVM profiling counters (`__llvm_profile_begin/end_counters`) directly, and diffs them at every `testCaseEnded` against the previous snapshot - whatever counters moved since the last test finished is that test's own coverage. This only works because Catch2 runs tests serially in-process; it would not hold under parallel test execution.

The diffed counters are counter indices, not function names - `PerTestCoverageLayout.cpp` decodes the `__llvm_profile_data` record layout at runtime (guessing/self-validating stride and pointer mode, since the record shape isn't stable across LLVM versions) to map each counter back to its function's `NameRef`, clang's MD5-hash-based PGO name. This is why per-test attribution needs a method-only build: only method-only lcov `FN:` names are the raw mangled name that hash was computed over, so a consumer can recompute `MD5(FunctionName)` offline and join on it.

Two correctness guards matter here: (1) `PrevCounterSnapshot` is seeded from live counters at `testRunStarting`, not zero, or the first test case would get blamed for all boot-time coverage (static init, module loading) that ran before it - this was a real bug, since fixed; (2) a test flagged `bImpure` (another module finished loading mid-test) gets its per-test attribution dropped entirely rather than risk crediting it with that module's one-time init. The result is written as `PerTestCoverageSidecar` JSON Lines, one line per test.

### 3. Selection

`SelectCoverageModules` is where a P4 diff meets the above. `ChangelistDiffReader` gets the CL's changed lines; `CoverageChecker` maps each one against `coverage.lcov` (remapping old line numbers forward if the file has drifted since capture) to a coverage status per line. `module-coverage-index.json` then answers, per touched function, which modules' builds executed it (`modulesTouched`) and - only if per-test data exists - which individual tests did (`testsToRun`, joined via the sidecar's `NameRef` hashes). Lines with no status resolve to `coverageGaps`. **The whole chain is only as good as its weakest link**: no `-MethodOnly` build means no `testsToRun`; a stale/drifted lcov means `StaleUnverified` instead of a trusted answer; a function absent from the index (see below) means a silent gap instead of a flagged one.

## Known limitations

- **`coverageGaps` function `"(unknown)"`** - a changed, uncovered line is bucketed under `"(unknown)"` when lcov has a `DA:` (line) record for it but no `FN:`/`FNDA:` (function-range) record bracketing it - e.g. top-of-file `#include`s/using-declarations, or template/macro-heavy code where lcov's function-range granularity doesn't line up. This is a genuine coverage gap, just one the tool can't attribute to a named function; it's grouped per-file rather than dropped so it isn't silently lost. See `CoverageChecker.cs`/`SelectCoverageModules.cs`.
- **A function with no `FN:` record at all is indistinguishable from a blank/comment line.** Some functions (e.g. `FActiveMountEvents::AddCompletion` in `ActiveMountsLoader.cpp`) get no `FN:` entry anywhere in a given `coverage.lcov`, not because they're untested but because llvm-cov didn't emit one for that build. A changed line inside one silently falls through `CoverageChecker`'s "not instrumentable" fallback and reports no gap - unless the line is also `NewSinceCapture`, in which case it correctly surfaces as `NewCodeNoCoverageData`. Only new-since-capture lines get that signal; a long-standing function missing from the index has no gap category to flag it.
- **A test with a module load mid-run loses all of its per-test attribution, not just the ambiguous part.** If another module finishes `StartupModule()`/lazy UObject registration while a test is executing, `ModuleCoverageIndex` can't tell which of that test's touched functions are its own vs. the just-loaded module's one-time init, so it skips per-test attribution entirely for that test (`PerTestCoverageSidecar.TestEntry.bImpure`). Module-level attribution is unaffected.
- **`-SelectModules` per-module coverage builds don't reliably exclude other modules' `Tests/` folders.** UBT's exclusivity check (`UEBuildModuleCPP.FindInputFilesFromDirectoryRecursiveTests`) only recognizes a `Tests/` folder sitting directly under the module root; the common `Private/Tests/`/`Public/Tests/` convention isn't recognized, so those tests still get compiled into every other module's per-module pass. Worked around, not fixed at the source: a test's module comes from its own defining file (`TestFile`, Catch2's `TestCaseInfo.lineInfo.file`) rather than which build happened to compile it in, so `testsToRun`/`testModules` attribution is still correct - the affected builds are just larger/slower than necessary.
- **Per-test module attribution is a file-path heuristic, not ground truth.** Each test's owning module is derived from `ModulePathUtils.ExtractModuleName` on the source file that defines the Catch2 `TEST_CASE` (Catch2's `TestCaseInfo.lineInfo.file`), i.e. the module directory just above `/Tests/`, `/Private/`, or `/Public/`. A test defined outside that directory convention (or one intentionally testing another module's internals from a nonstandard location) would attribute wrong. `-NarrowToTests` is opt-in for this reason - it's newer and less proven than plain module attribution, and falls back to the full touched-module set if the index has no per-test attribution or no test matches.
  - The existing `UE_LLT_WITH_MODULE_TAGS`/`LLT_MODULE_TAG` Catch2 auto-tagging (`TestHarness.h`, driven by `UE_MODULE_NAME`) was considered as an alternative but isn't usable as-is: there's no marker distinguishing an auto-injected module tag from an ordinary hand-written Catch2 tag, and adding one would require patching third-party Catch2 headers, which is out of scope.
- **A test can resolve to a module its own diff never touched.** `testsToRun` is discovered per-function via `Index.FindTests`, so a test that happens to exercise a changed function from a different module (e.g. a shared `Core` string utility) shows up too - correctly, since it did run that code - even though `modulesTouched` and the test's own owning module differ.
- **Horde artifacts only reflect submitted or shelved revisions.** `RunSelectedCoverageTests`/`FetchCoverageLcov` fetch whatever the target stream's Horde job last built from - local pending-changelist edits that were never shelved are invisible to it. Shelve (`p4 shelve`) before relying on a fresh Horde run to pick up local changes.
- **`FetchCoverageLcov` requires an explicit `-Stream=`** when run outside a Horde job step and outside a P4-enabled UAT context (unlike `SelectCoverageModules`/`RunSelectedCoverageTests`, it isn't `[RequireP4]`), so `DeriveLocalStreamId`'s P4-stream fallback isn't always available to it.
- **lcov line-number drift.** Coverage is captured at a specific CL; if a file has since changed, `CoverageChecker` remaps old line numbers to new ones via a diff-based mapping and reports `StaleUnverified` instead of a trusted covered/uncovered status once drift exceeds a threshold (interpolated function ranges are similarly untrusted). A stale enough file may just show `NoCoverageData`/`NewCodeNoCoverageData` for genuinely new lines.
- **Command-line length.** Test names selected for a run are ultimately collapsed into one comma-joined, quoted Catch2 positional argument at the Gauntlet-to-test-binary hop (`RunLowLevelTests.cs`'s `GetUnrealAppConfig`) - the tightest of the pipeline's command-line hops, bound by the OS `CreateProcess` limit (~32,767 chars on Windows). Ordinary CLs (tens of test names) are far below this; it would only become a concern with an unusually large `-NarrowToTests` selection.
