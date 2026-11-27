# VectorVMCompilerTest

A standalone test tool for the two VectorVM (CPU Niagara) shader compilers:

| Name in the tool | Shader format | Pipeline |
|---|---|---|
| **HLSLcc** | `VVM_1_0` | HLSL -> HLSLcc / GLSL IR -> VectorVM bytecode. The original compiler, used as the reference. |
| **DXC** | `VVM_DXC` | HLSL -> DXC -> SPIR-V -> VectorVM IR -> VectorVM bytecode (`ShaderFormatVectorVM/Private/VectorVMSpirv*.cpp`, `VectorVMIR*.cpp`). |

The tool compiles HLSL with either compiler or both, outside the editor, and compares the results at three levels:

1. **Structural** (always, when both compile): op count, temp registers, constants, and the external function table.
2. **Semantic** (always, when both compile): the expression that produces each output channel, compared by hash.
3. **Execution** (`-exec`): both bytecodes run on the real VM runtime with the same generated inputs, and every output
   value is compared.

It also has a batch mode for whole content dumps (the "audit"), and a set of hand-written HLSL programs with expected
results (the "test bed").

Both compilers produce bytecode that then goes through the shared VectorVM optimizer (`Runtime/VectorVM/Private/
VectorVMOptimizer.cpp`) at load time. The structural and semantic comparisons look at compiler output *before* that
optimizer. Execution runs the *optimized* code, which is what ships, so only `-exec` tests the optimizer.

---

## Contents

| File | Purpose |
|---|---|
| `Private/VectorVMCompilerTest.cpp` | Entry point, command line, single-file mode, audit mode, structural diff, CSV output. |
| `Private/VectorVMSemanticDiff.cpp` | Per-output-channel expression comparison of the two assembly listings. |
| `Private/VectorVMExecHarness.cpp/.h` | Runs bytecode on the VM (optimizer + `ExecVectorVMState`) and compares or prints the outputs. |
| `audit_parallel.ps1` / `.bat` | Runs an audit across many processes and merges the CSVs. |
| `run_testbed.ps1` / `.bat` | Runs every `TestBed/*.usf` program and checks it against its declared expectation. |
| `TestBed/` | Hand-written HLSL test programs and bug repros. |

**Engine entry points it uses**, all declared in `Developer/ShaderFormatVectorVM/Internal/VectorVMTestCompile.h`:
- `TestCompileVectorVMShader` (HLSLcc)
- `TestCompileVectorVMShaderDXC` (DXC)
- `TestGetVectorVMCbufferByteSize` (cbuffer layout and preprocessed source, used by `-exec`)

`-exec` also reads the optimizer's data set remap tables from `Runtime/VectorVM/Private/VectorVMEditor.h`. The Build.cs
adds that private folder to the include path.

---

## Building and running

```
Engine\Build\BatchFiles\Build.bat VectorVMCompilerTest Win64 Development
```

The binary is `Engine/Binaries/Win64/VectorVMCompilerTest.exe`. Run it from the workspace root. It maps `/Engine` to
`Engine/Shaders` and `/Plugin/FX/Niagara` to `Engine/Plugins/FX/Niagara/Shaders`.

Rebuild the tool after any change to ShaderFormatVectorVM or VectorVM; it links them statically.

**Exit codes:**
- Single-file mode returns 0 when every requested compile succeeds and (with `-exec`) no channel mismatches; otherwise 1.
  A structural or semantic difference alone does not fail the run: those reports are informational.
- `run_testbed.ps1` returns the number of programs whose result did not match their expectation.

---

## Single-file mode

```
VectorVMCompilerTest -hlsl=<file.usf> [options]
VectorVMCompilerTest -generated=<niagara-script.usf> [options]
```

| Option | Meaning |
|---|---|
| `-hlsl=<file>` | A standalone shader. It must be `.usf`/`.ush` and include `/Engine/Public/VectorVM.ush` (or at least `/Engine/Public/Platform.ush`). |
| `-generated=<file>` | A Niagara-generated script, such as one dumped by `NiagaraDumpByteCode`. The file is injected as `/Engine/Generated/NiagaraEmitterInstance.ush`, and the real `NiagaraEmitterInstanceShader.usf` is compiled around it, so this goes through the same path as an editor compile. `-hlsl=` is optional in this case and defaults to that usf. |
| `-entry=<name>` | Entry point. Default: `SimulateMain`. |
| *(neither `-dxc` nor `-hlslcc`)* | Run both compilers and print the structural and semantic diffs. |
| `-dxc` / `-hlslcc` | Run only that compiler. |
| `-dump=<dir>` | Write `dxc_asm.txt`, `hlslcc_asm.txt`, and DXC's SPIR-V disassembly to `<dir>`. |
| `-bench=<N>` | Compile N times per compiler and report min/avg/max wall time. The first run includes DLL start-up, so use N >= 3 for timing. |
| `-exec[=<N>]` | Run the bytecode on the VM; see [Execution harness](#execution-harness--exec). |

**Output, per compiler:**
- `NumOps`, `MaxTempRegisters`, `InternalConstants`, `ExternalFunctions`.
- The external function table, with each input slot marked `R` (register) or `C` (constant).
- The full assembly listing.

### Structural diff
With both compilers, each of these is reported as `[ok]` or `[MISMATCH]`:
- `NumOps`, `MaxTempRegisters`, `ConstantCount`, `FunctionCount`.
- For each external function: name, output count, and the `R`/`C` location of every input slot.

The function rows (`Function[NN] ... [MISMATCH]`) are the only check of external function arity, which has to match
what the data interface expects at runtime. Compile time and byte identity of the bytecode are also printed, for
information only; register allocation alone makes the bytes differ.

### Semantic diff
`VectorVMSemanticDiff.cpp` parses both assembly listings and walks each one forward once. It keeps a 64-bit content
hash of the expression held in each register:
- Literals and cbuffer reads are leaves.
- Commutative ops sort their children before hashing.

So register numbering and operand order do not matter. At every output instruction it records the hash of the stored
expression, keyed by data set and channel, and then compares the two compilers channel by channel.

A mismatch prints a short display form of both expressions. Many mismatches are differences in **form, not meaning**:
- `rsq(x)` vs `1/sqrt(x)`;
- lerp written as `a + t*(b-a)` vs `a*(1-t) + t*b`;
- matrix-vector products summed in a different order;
- mad fusion.

Treat the semantic diff as a pointer to where to look; `-exec` is the correctness check.

`PrintChannelSlice()` dumps the full dependency slice of one channel from both listings, for drilling into a
mismatch. There is no command-line switch for it; uncomment one of the calls near the end of `main` and set the data
set, channel and output path.

---

## Execution harness (`-exec`)

```
VectorVMCompilerTest -hlsl=<file.usf> -exec[=N] [-execseed=S] [-exectol=T] [-execnonfinite]
                     [-execparams=Name=V,Vec=a;b;c] [-execprint=K] [-execdumpopt]
```

**What it does:**
1. Gets the cbuffer layout and the preprocessed source from the engine (`TestGetVectorVMCbufferByteSize`).
2. Types every cbuffer dword, bool input register and external function output from the HLSL declarations
   (`ParseVMExecDataTypes`). Niagara bools are 0 / -1, and the VM's logic and select ops are bitwise, so feeding a bool
   anything else would make two correct compilers disagree.
3. Loads each compilation the way the runtime does (`OptimizeVectorVMScript`). The constant table is the cbuffer
   followed by that compilation's literals.
4. Generates inputs:
   - One deterministic random stream per input register, so an instance's inputs do not depend on the instance count.
   - Bool registers get 0 / -1.
   - Int registers that can feed IDs are kept in a safe range.
5. Replaces every external function (data interface) with a **stub**. Its outputs are constants derived from the
   function name, output index and declared output type. Both compilations call the same names, so they see the same
   values, and everything downstream of a call is still compared. What the real data interface would do with the
   call's inputs is **not** tested. Outputs with no matching declaration are 0, the one bit pattern that is a valid
   float, int and bool.
6. Runs instance counts **1, 5 and N** (default N = 256), to cover the partial last 4-wide vector.
7. Runs **every compilation twice** at every count. `rand` is seeded from the clock, so any channel that changes
   between two runs of the *same* bytecode is marked nondeterministic and skipped. Any data set with such a channel
   never has its instance count compared, since `rand` feeding a kill decision changes the count.
8. Compares every output register either compilation writes, plus each data set's final instance count:
   - **Floats:** relative tolerance `-exectol` (default 1e-4), absolute 1e-6.
   - **Half outputs:** a tolerance that matches the half format.
   - **Ints and bools:** exact.
   - **Claimed but unwritten:** an instance that was claimed but still holds the fill pattern fails, even when both
     compilations drop it the same way. This catches stores lost in the VM optimizer.

**Result:**
- `Exec result: PASS` or `FAIL`, with counts of identical, within-tolerance, mismatched and nondeterministic channels.
- Up to 12 mismatching channels are listed, each with sample values.
- With a single compiler (`-dxc` or `-hlslcc`), or with `-execprint`, a table of the first K instances' inputs and
  outputs is printed instead (or as well).

| Option | Meaning |
|---|---|
| `-exec=<N>` | Largest instance count (1 to 1,048,576). Default 256. |
| `-execseed=<S>` | Input seed. Default 1. |
| `-exectol=<T>` | Relative float tolerance. Default 1e-4. |
| `-execnonfinite` | Also feed +-INF, NaN, denormals, values at the runtime's 1e-8 div/rcp/rsq/sqrt guards, and +-1e6. The two compilers can legitimately differ here; use it to look for folds that do not match the runtime guards. |
| `-execparams=<list>` | Set cbuffer members by name, overriding the generated values: `Name=Value`, with `;` between vector components (`Gravity=0;0;-980`). An unknown name is an error. Use it to put branches or modes in a realistic state. |
| `-execprint=<K>` | Print K instances per channel. Also prints the per-compiler tables when both compilers run. |
| `-execdumpopt` | Log each script as the VM optimizer rewrote it, which is the code that actually executes. In this tool, op names show as `__OP__N`. |

### Known blind spots
- **External functions are stubbed** (see step 5 above).
- **Killed instances.** If generated inputs make `AcquireIndex` kill every instance, nothing is compared and the run
  still passes. Check the instance counts in the report, or use `-execparams` to keep instances alive.
- **Outputs only.** Two compilations that compute the same outputs through different internal values pass.
- **Snippets must claim instances:** call `AcquireIndex(DataSet, true)`, or the VM writes no outputs at all.

---

## Audit mode (whole content)

The audit compiles every script in a `NiagaraDumpByteCode` dump and records per-script results in a CSV. Run it before
and after a compiler change, then compare the two CSVs.

### 1. Produce the inputs
Use the `NiagaraDumpByteCode` commandlet with a built editor for the project:

```
UnrealEditor-Cmd.exe <Project>.uproject -run=NiagaraDumpByteCode -HLSL -AuditOutputFolder=<dir>
    -unattended -nopause -nullrhi -nosplash
```

- This writes `<dir>/<timestamp>/<hash>/<Emitter>/<Script>.usf`, plus the engine's `.vm` listing next to each.
- By default it dumps `/Game` only. Other switches:
  - `-ALLPATHS` adds plugin and Game Feature content.
  - `PackagePaths=a,b` or `FilterCollection=<name>` narrow the scope.
  - `-IncludeDev`, `-GPU`.
  - `-COOKED` (bakes rapid-iteration parameters and trims attributes), `-BAKED`, `-TRIMMED`.
- Scripts whose cached compile is still valid are **not** recompiled, and a DDC hit carries no HLSL.
  - To force fresh HLSL, pass `-COOKED` or `-TRIMMED`, or point the run at an empty DDC (for example `-ddc=Cold`).
  - When the command line contains paths, run it from Git Bash with `MSYS_NO_PATHCONV=1`.

### 2. Run it

Prefer the parallel wrapper:

```
audit_parallel.bat -AuditDir <dump>\<timestamp> -NumJobs <N> -HLSLcc [-Exec] [-DumpFails <dir>] [-DumpDir <dir>]
                   -CsvOut <results.csv>
```

**How it works:**
- The sorted file list is split into N slices, one `VectorVMCompilerTest -audit=... -range=Start,Count` process each,
  and the per-slice CSVs are merged.
- HLSLcc is not thread safe, so separate processes are the only parallelism available with `-HLSLcc`. The in-process
  `-parallel` switch only works for DXC-only runs.
- Per-slice logs go to `%TEMP%\VVMCompilerTest_<timestamp>` and are deleted after the merge; only the CSV is kept.

**Options:**
- Without `-HLSLcc`, only DXC runs.
- `-Exec` needs `-HLSLcc`, because it compares against HLSLcc.
- `-DumpFails` writes debug files for failing scripts only.

The underlying switches are `-audit=<dir> [-hlslcc] [-exec] [-csv=] [-range=Start,Count] [-dump=] [-dumpfails=]
[-parallel]`.

### 3. CSV columns

| Group | Columns |
|---|---|
| Always | `Script, DXC_Pass, DXC_NumOps, DXC_MaxTempRegs, DXC_InternalConsts, DXC_FunctionCount, DXC_TimeMs, DXC_Error` |
| With `-HLSLcc` | `HLSLcc_Pass, HLSLcc_NumOps, HLSLcc_MaxTempRegs, HLSLcc_InternalConsts, HLSLcc_FunctionCount, HLSLcc_TimeMs, HLSLcc_Error` |
| With `-Exec` | `Exec_Status` (PASS / MISMATCH / ERROR / SKIP), `Exec_Channels, Exec_Mismatched, Exec_Nondeterministic, Exec_ExtFunctions, Exec_Detail` |

- **`*_TimeMs`** is wall time for the whole compile (preprocess to bytecode) for that compiler. With one job per
  core, the absolute numbers are inflated, but the ratio between the two compilers is fair.
- **Encoding:** the CSV is UTF-8 with a BOM; in Python, open it with `encoding='utf-8-sig'`.

**What to look at when comparing two audits:**
- pass counts;
- scripts whose `DXC_NumOps` went up;
- `DXC_FunctionCount` changes, since arity has to match the data interfaces;
- any `Exec_Status` other than PASS.

The audit does not check external function arity against HLSLcc. Use single-file mode on a suspect script and read
its `Function[..]` rows.

---

## Test bed

`TestBed/` holds hand-written programs that exercise one area each, plus `repro_*.usf` files that pin down specific
bugs. Every program includes `/Engine/Public/VectorVM.ush` (the VM's HLSL API) and declares in its header how it is
run and what result to expect:

```
// VectorVM test bed NN: <title>
// <what it covers and why>
// VVMTEST: -exec=256 [-execparams=...] [-exectol=...] [-execnonfinite]
// VVMTEST-EXPECT: PASS | MISMATCH <reason> | DXC_FAIL <reason> | HLSLCC_FAIL <reason>
// VVMTEST-STRESS: yes        (optional: large programs used for compile-time measurements)
```

### Running

```
run_testbed.bat [-Filter <wildcard>] [-NumJobs <N>] [-Bench <N>] [-CsvOut <file>] [-IncludeRepros] [-KeepLogs]
```

**How it works:**
- Each program runs as its own `VectorVMCompilerTest -hlsl=<file> <VVMTEST args>` process, `NumJobs` at a time.
- The actual result is one of:
  - `DXC_FAIL` or `HLSLCC_FAIL` (a compile failed);
  - `PASS` or `MISMATCH` (from `-exec`);
  - `NO_EXEC`.
- A program passes when that result equals its `VVMTEST-EXPECT`.

**Options:**
- `repro_*.usf` files run only with `-IncludeRepros`.
- `-Bench <N>` also times each compiler separately on `VVMTEST-STRESS` programs.
- Logs are deleted when everything passes, unless `-KeepLogs` is given.

The whole bed takes a few seconds with 16 jobs.

### Programs

| # | Area |
|---|---|
| 01-06 | Math: transcendentals, signed int and bit ops, bool/select, interpolation and easing, constant-folding bait (values the compiler cannot see are 0/1), numeric algorithms. |
| 07-12 | Composites: swizzles and partial writes, matrices, nested structs and struct out-params, local arrays, quaternions, composite values merged across branches. |
| 13-17 | Control flow: nested if/else ladders, switch, constant-trip loops, helper call graphs, branchy vs branchless culling. |
| 18-22 | VM operations: compaction across two data sets, persistent IDs, no-advance/half/bool inputs, ExecIndex, stat scopes and dead `rand`, user external functions. |
| 23-27 | Applied simulations: particle integrator with collision, noise biomes, spline ribbon with Frenet frames, colour grading, two-bone IK. |
| 28-30 | Stress (`VVMTEST-STRESS`): register pressure, multi-substep solver, kitchen sink (thousands of ops). |
| 31 | VM optimizer same-input fusion (`sin_cos`), checked against unfused code compiled by the other compiler. |
| `repro_*` | One bug each. Fixed bugs expect `PASS` and act as regression tests. Known reference-compiler (HLSLcc) bugs expect `MISMATCH`, and known DXC limitations expect `DXC_FAIL`; the reason is written in the header. |

### Writing a test program
- **Inputs:** read them with `InputData*`, so DXC cannot constant-fold the code under test. Read each input register
  only once.
- **Register indices:** bool and int inputs and outputs share **one** register index space, so do not overlap them.
- **Claim instances:** call `AcquireIndex(0, true)` before writing outputs.
- **Make branches deterministic:** cbuffer members set through `-execparams` put branches and modes in a known state.
- **HLSLcc rejects or miscompiles some constructs**, so keep them out of anything HLSLcc must compile, or split the
  code with `#if COMPILER_DXC`:
  - rejects `switch`, multiple returns, some nested if/else-if forms, `any()`/`all()`, and integer `%`, `smoothstep`
    and `uint` arithmetic;
  - miscompiles `M * s`, `p.xz = p.zx`, loop-carried accumulators, and `Modulo` inside `[unroll]` loops.
- **DXC rejects** `reflect`/`refract`/`distance`, rolled loops with `break`/`continue`, `uint` arithmetic, side effects
  inside branches, and `float3(scalar)`.
- **Repro naming:** name a repro `repro_<theme>_<n>.usf`, and say in its header what goes wrong, on which compiler.

---

## Other switches for compiler work

These live in the engine, not in this tool:
- **`fx.Niagara.Compiler.UseVVMDXC`:** 0 = use the project setting `NiagaraSettings.bUseVVMDXC`, 1 = force VVM_DXC,
  -1 = force VVM_1_0.
- **`r.VectorVM.Compiler.ValidateDXC=1`:** an editor DXC compile also compiles with HLSLcc and logs a bytecode diff per
  script.
- **`r.VectorVM.Compiler.DXCFailOnSpirvPassError`:** turns SPIR-V optimizer pass errors from warnings into compile
  errors.
- **`fx.DumpParticleData=1`:** dumps runtime particle data. Use it to compare a script's actual behaviour between the
  two compilers in the editor or in a game, including real data interfaces.

## Versioning reminder

Any change that alters compiler output must bump the cache keys, or stale compiled scripts are reused:

| What changed | Bump |
|---|---|
| DXC path output | `UE_SHADER_VECTORVM_DXC_VER` in `ShaderFormatVectorVM.cpp` |
| VectorVM optimizer output | `OptimizerVersion` in `VectorVMOptimizer.cpp` |
| Either of the above, so assets recompile | `Niagara_LatestScriptCompileVersion` |

Assets embed their compiled VM data and reuse it whenever the compile id matches. The two format and optimizer GUIDs
are only part of the DDC key, not the compile id, so `Niagara_LatestScriptCompileVersion` has to be bumped as well.
