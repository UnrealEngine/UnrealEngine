# VerseCompileBench

A lightweight, standalone program that benchmarks Verse compilation and reports per-phase timings, so compiler
performance can be tracked as changes are made. It drives the same `CreateProjectSource -> IncrementalizeProjectSource
-> BuildAll` path the editor uses, but loads no Fortnite content, so runs are fast and reproducible. Confirm
correctness separately with `VerseTestScriptCmd` on the `Tests/Incremental` fixtures - this harness only measures.

## Build & run

```
./Engine/Build/BatchFiles/Build.bat VerseCompileBench Win64 Development -WaitMutex
./Engine/Binaries/Win64/VerseCompileBench.exe
```

By default it runs the synthetic project. Flags:

| Flag | Meaning |
|------|---------|
| `-Profile=<name>` | Generation profile: `graph-only` (default; trivial bodies, pure graph/link benchmark), `small` (smoke), `module` (rich bodies, calibrated to a real internal game module), `game` (multi-module ~4x). Rich profiles exercise SemanticAnalysis/IrGeneration/CodeGen/Localization. |
| `-Histogram` | Print the selected profile's construct histogram (files, lines, classes, structs, interfaces, enums, @editable, localizes, funcdefs) and exit. |
| `-Iterations=N` | Timed iterations per scenario (median/min reported). Default 5. |
| `-Warmup=N` | Warmup iterations (not timed). Default 1. |
| `-Seed=N` | Seed for the synthetic project graph. |
| `-JsonDir=<dir>` | Where per-project `<name>.json` results are written. |
| `-ColdOnly` | Run only the `cold` and `settled` scenarios (applies no source edits). |
| `-trace=cpu -tracefile=<path>` | Emit a `.utrace`; each compiler phase appears as a named scope. |

## Scenarios

Each project is driven through: `cold` (release + full compile), `settled_noop`, `body_change` (non-API edit to the
edit-target package), `settled_after_body`, `steady_body_change`, `interface_change` (adds a public definition),
`settled_after_interface`. Every scenario records total plus `CreateSource` / `Incrementalize` / `BuildAll` and the six
compiler phases (`Parse`, `SemanticAnalysis`, `Localization`, `IrGeneration`, `CodeGen`, `Link`), sourced from the
`OnBuildStatistic` phase-event sink (no compiler edits). A rebuild-set check guards that each scenario recompiles the
expected package band.

> Note on `body_change`: the current engine recompiles the edit target's dependents on a body-only change, same as an
> interface change. The harness accepts the whole band and reports the compiled-package count, so if body-only rebuilds
> are later narrowed to just the edited package, the win shows up directly in the table.

## The synthetic project

`FBenchProject` generates a UEFN-scale graph (~100 VNI, 50 asset, 50 user packages in core/mid/leaf tiers with a
depth-6 chain and a widely-shared `U005`), shape-equivalent to `VerseTestScriptCmd/Tests/Incremental/
generate_09_large_project_perf.py` but not byte-identical (it uses `FRandomStream`). All packages compile from source.

## Profiles

The `-Profile=<name>` flag selects what kind of Verse the synthetic project emits. Use `-Histogram` to print the exact
construct counts (files, lines, classes, structs, interfaces, enums, @editable, localizes, funcdefs) for a profile and
exit; the selected profile's histogram is also printed once above the results table on every normal run.

- `graph-only` (default) is the original trivial-body synthetic: empty function bodies, so it is a pure graph/link +
  incremental benchmark that stresses the dependency graph and relink path rather than per-function code generation.
- `small` / `module` / `game` emit representative Verse: classes with inheritance and typed members, interfaces with
  effect specifiers and `<override>` implementations, structs, enums, options/maps/arrays, control flow, `@editable`
  members, and `<localizes>` messages. They exercise SemanticAnalysis, IrGeneration, CodeGen, and Localization with
  realistic per-function load. `small` is a tiny smoke profile; `game` is a multi-module profile roughly 4x the size of
  `module`.
- `module` is calibrated to within ~±20% of a real internal game module: ~286 files, ~42k lines, ~878 classes,
  ~43 structs, ~19 interfaces, ~34 enums, ~280 @editable, ~364 localizes. Use `-Histogram` to see the exact numbers.

The rich profiles add a gated dependency on `Verse/Verse` (for `message` / `<localizes>`) and
`VerseSimulationMetadata/VerseSimulationMetadata` (for `@editable`); these are native packages the bench already links,
so no Fortnite content is needed.

## Real projects (Fortnite commandlet)

To benchmark a real UEFN project's hand-written Verse with realistic code (non-empty bodies, class hierarchies), use the
separate Fortnite commandlet `VerseCompileBenchFortnite`, which loads real projects in-process:

```
VerseCompileBenchFortnite -Projects=<a>+<b>
```

The standalone Program above is the FN-free Tier 1 path (synthetic generation only); the Fortnite commandlet is the
Tier 2 path for real projects. The earlier in-Program capture/bundle workflow (`-Bundle`, `-ProjectsDir`,
`CapturedBenchmarkProject`, persist-to-disk) was removed in favor of this split — see
`Docs/2026-11-04-capture-removal-refactor-design.md`.

### Known limitation: asset-reflection packages

A real project's user code uses `/Verse.org/Assets` types (`mesh`, `material`, `texture`, `MakeAsset`, ...). That
package (`VerseEngine/VerseAssets`) is a native VNI package whose asset types are UObject-reflected: compiling against it
requires its C++ module, which depends on the engine and its editor-only data, which in turn pulls the full editor
(`UnrealEd`) through the engine launch path. There is no lightweight, Fortnite-free way to satisfy it. This is why real
projects are benchmarked by the Fortnite commandlet rather than the FN-free standalone Program.

The handful of foundational native packages that are needed and *do* link without the engine
(`VerseSimulationMetadata`, `EpicGamesEngineRestricted`, `VerseSpatialMath`, `EpicGamesTemporary`, `VerseColors`) are
linked into the bench and loaded at startup so their attribute handlers and used types resolve. The synthetic project
exercises the full compiler without this asset-reflection limitation.
