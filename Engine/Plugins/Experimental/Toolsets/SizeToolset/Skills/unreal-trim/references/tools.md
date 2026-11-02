# Tools and commands

## 1. In the stock 5.9 engine (works on any project)

| Need | Command or setting | Output |
|---|---|---|
| Module graph of a target | `RunUBT.bat <Target> <Platform> <Config> -Project=<p>.uproject -Mode=JsonExport -OutputFile=<json>` | binaries, modules, public/private dependencies |
| Plugins the build enabled | the receipt `Binaries/<Platform>/<Target>.target` (`Plugins`, `BuildPlugins`) | |
| Container listing | `UnrealPak.exe IoStore -List=<Paks>\*.utoc -csv=<csv>` | one row per chunk: package, chunk type, size, compressed size, class (when known) |
| Container imports | `UnrealPak.exe IoStore -Describe=<Paks>\global.utoc -DumpToFile=<txt> [-PackageFilter=<wildcard>]` | packages, exports, imports |
| Container diff | `UnrealPak.exe IoStore -Diff -Source=<old.utoc> -Target=<new.utoc> -DumpToFile=<txt>` | |
| Pak listing | `UnrealPak.exe <file.pak> -List` (unencrypted) or the staging response files `PakList_*.txt` | |
| Asset sizes from the registry | `WriteBackMetadataToAssetRegistry` in packaging settings, then `-run=AssetSizeQuery -AssetRegistry=<file> -Show=0 -CSV=<csv> -CSVType=Assets` | class and asset sizes |
| Asset registry tools | `-run=DumpAssetRegistry`, `-run=DiffAssetRegistries`, `-run=DiffCook` | |
| Shader types and keys | `-run=DumpMaterialShaderTypes`; stable keys `Saved/Cooked/<Platform>/<Project>/Metadata/PipelineCaches/ShaderStableInfo-*.shk`; `-run=ShaderCodeLibraryTools` | |
| Cook dry run | `-run=cook -targetplatform=<P> -CookList -showrejected -cookshowinstigators` | `LogCookList` lines: package, rejected or not, instigator chain |
| Cook scope switches | `-map=`, `-PACKAGE=<a>+<b>`, `-COOKDIR=`, `-NEVERCOOKDIR=`, `-COOKCULTURES=`, `-SkipSoftReferences`, `-SkipHardReferences`, `-NoGameAlwaysCook`, `-NoDefaultMaps` | |
| What loads at run time | `UE_ENABLE_ASSET_READ_LOGGER=1` (target define), run with `-LogAssetReads[=<csv>]`, console `AssetReadLogger.SweepAndFlush` | CSV per unique package |
| Linker map (Windows) | `bCreateMapFile = true` in Target.cs | `<exe>.map` |
| wasm symbol map | the web platform's Test and Shipping links | `<Target>.js.symbols` (`index:name`) |
| Texture streaming state | console `ListStreamingTextures`, `ListTextures` | wanted vs resident sizes |
| Unity file sizes (compile time only, not binary size: do not confuse) | UBT `-Mode=ProfileUnitySizes` | |

## 2. Shipped with the 5.9 trim skill (`scripts/`; TRIM-n names the 5.9 work item that delivered it)

Each script prints `--help`; Python 3 standard library only (`brotli` is used when it imports, else the stage's `.br`
siblings are read). If a script is missing in your engine, the measure sub-skill describes the file formats so you can do
the same with a short script.

| Script | Does | Item |
|---|---|---|
| `trim_report.py stage <stage> [--compare <report or stage>] [--epic]` | size of a stage on every yardstick (wire `.br`, web before play and late, install, Epic store emulation); containers by chunk type, class (export maps), folder and package; shader libraries; pak entries by group (pak index, or `--paklists`); JSON + Markdown + per-package table | TRIM-2 |
| `trim_report.py ledger add <report.json> --ledger <file> --step <n> --note <lever>` / `ledger render` | the ledger row and table | TRIM-2 |
| `trim_code.py relink --rsp <link.rsp> --out <dir>` | re-run a wasm link from UBT's response file with a linker map and symbol map (Development links write neither) | TRIM-3 |
| `trim_code.py wasm <wasm> --map <map> [--symbols ...] [--brotli]` / `exe <map>` / `compare` | code and data by module and owner (plugin, engine folder, third party, toolchain); per-module Brotli; function count against the browser limit; generated-code kinds (UHT thunks and registration, static init/destructor stubs, delegates, containers) | TRIM-3 |
| `trim_plugins.py check` / `graph` / `why <Module>` / `diff` | denied but linked, enabled but unbuilt; per plugin its modules, bytes, who links it (the edges to cut) and what leaves with it | TRIM-4 |
| `trim_usedset.py merge` / `phases` / `neverread` | the used set from read logs; boot and late sets at the interactive time + margin; cooked but never read, minus keep rules | TRIM-8 |
| `trim_closure.py closure --roots <maps> --ini <Config dirs>` / `why` | hard-reference closure of a root set from the stage's container headers (plus the package-deps export when present); the root maps' World Partition cells and external actors and the packages config files name count as needed; who keeps a package | TRIM-8 |
| `trim_cooklist.py parse` / `why` / `diff` | the cook dry run: instigator kinds, top referencers, predicted bytes, chains, list diffs | TRIM-8 |
| `validate/trim_logscan.py <log> --baseline <log>` | the log scan of the validate sub-skill (new failure lines, changed identity lines) | TRIM-15 |
| `trim_skillcheck.py` | static check of this skill tree (frontmatter, links, named scripts) | TRIM-1 |

Planned, not shipped yet (do the step by hand with the formats in the measure sub-skill): text and data-segment census of a
wasm, cooked-import queries by module, the reflection-strip list generators (TRIM-6), the content class tools for textures,
audio, meshes, redirects and pak variants (TRIM-9), the container relayout (TRIM-12), the look, listening and performance
gate scripts (TRIM-16).

## 3. 5.9 engine features the skill uses when present

| Feature | How to tell it is there | Item |
|---|---|---|
| IoStore `-PackageDepsCsv` (with `-csv=`; columns PackageId, DepPackageId, DepType) | `packages.deps.csv` next to the IoStore CSV; "Wrote package dependency export" in the log | TRIM-8 (in 5.9) |
| Cooker `-PackageListFile=<file>` (roots, as `-PACKAGE=`), `-NeverCookListFile=<file>` (folders, as `-NEVERCOOKDIR=`) | "PackageListFile: N entries from ..." in the cook log | TRIM-8 (in 5.9) |
| Asset Manager `PackageChunkListFiles` (`ChunkId`, `File` per entry) | `AssetManagerSettings` in Project Settings; "PackageChunkListFiles: N packages to chunk C" in the cook log | TRIM-8 (in 5.9) |
| "Disabled plugins win": `bDisabledPluginsOverrideDependencies` (UBT `-DisabledPluginsOverrideDependencies`); UBT's warning "Module 'X' of plugin 'Y' is built, but the target ignores that plugin as a dependency" | `TargetRules` property | TRIM-4 (in 5.9) |
| Trim profiles: `ApplyTrimProfile("WebMinimal" \| "DesktopMinimal")` | `Engine/Config/TrimProfiles/*.json` | TRIM-5 (in 5.9) |
| Size-report outputs: `bWriteSizeReport` (UBT `-WriteSizeReport`): Windows linker map; HTML5 `<Target>.wasm-ld.map` and `.js.symbols` | `TargetRules` property | TRIM-3 (in 5.9) |
| HTML5 size options: `-Oz`/`-Os` for `OptimizeForSizeModules` with `.bHonorSizeOptimization` (`-HTML5SizeOpt`), `HTML5Platform.LinkOptimization` (`-HTML5LinkOpt=`), `.LTO` (`-HTML5LTO=`), `.bDuplicateFunctionElimination` (`-HTML5DFE`) | `HTML5TargetRules` fields | TRIM-10 (in 5.9) |
| UHT class deny and thunk strip lists | `TargetRules` properties for the list files | TRIM-6 |
| Global shader request record and reach mask | `-RecordGlobalShaderRequests`, `r.Shaders.ProjectReachableGlobalPermutations` | TRIM-7 |
| Engine feature switches (`UE_TRIM_*`) | the switch table in the code sub-skill's section 7 | TRIM-13 |
| Lossless packaging switches (shader group cache and format, packed DF mips, Nanite fallback zeros, compressed global container) | the switches named in the delivery and shaders sub-skills | TRIM-14 |
| `-TrimSummary` end-of-run line | `LogTrim` in the run log | TRIM-15 |
| AI-callable `size.*` functions | `ListSkills`/the toolset list | TRIM-17 |
