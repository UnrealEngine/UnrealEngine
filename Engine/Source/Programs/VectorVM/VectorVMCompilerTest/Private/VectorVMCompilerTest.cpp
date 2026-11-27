// Copyright Epic Games, Inc. All Rights Reserved.
//
// VectorVMCompilerTest - standalone tool for iterating on the VVM_DXC DXC/SPIR-V
// compilation pipeline without needing to launch the editor or game.
//
// Usage:
//   VectorVMCompilerTest -hlsl=<path>                    run both HLSLcc and DXC paths, show diff
//   VectorVMCompilerTest -hlsl=<path> -dxc               DXC (VVM_DXC) path only
//   VectorVMCompilerTest -hlsl=<path> -hlslcc            HLSLcc (VVM_1_0) path only
//   VectorVMCompilerTest -hlsl=<path> -entry=<name>      override entry point (default: SimulateMain)
//   VectorVMCompilerTest -hlsl=<path> -bench=<N>         run each path N times; report min/avg/max timing
//   VectorVMCompilerTest -hlsl=<path> -dump=<dir>        write assembly text files to <dir>/dxc_asm.txt
//                                                        and/or <dir>/hlslcc_asm.txt; also writes
//                                                        <dir>/dxc_spirv.disasm (DXC path only)
//
//   For full Niagara emitter shaders, use -generated= instead of -hlsl=:
//   VectorVMCompilerTest -generated=<path>
//     Injects <path> as /Engine/Generated/NiagaraEmitterInstance.ush and compiles
//     /Plugin/FX/Niagara/Private/NiagaraEmitterInstanceShader.usf - the same
//     pipeline used by the real Niagara shader compiler.
//
//   Batch audit mode (consumes NiagaraDumpBytecodeCommandlet -HLSL output):
//   VectorVMCompilerTest -audit=<dir>
//     Walks <dir> recursively for *.usf files produced by the commandlet, compiles
//     each via DXC and reports pass/fail.  Add -hlslcc to also compile HLSLcc and
//     show a structural diff summary.  Add -dump=<out> to write per-script
//     assembly files to <out>/<relative-path>/.
//   VectorVMCompilerTest -audit=<dir> -dumpfails=<out>
//     Same as -dump= but only writes debug files (SPIR-V disassembly, VVM assembly)
//     for scripts that FAIL DXC compilation.  Useful for investigating translator
//     errors without generating output for the thousands of passing scripts.
//   VectorVMCompilerTest -audit=<dir> -parallel
//     Process scripts concurrently.  Disabled automatically when -hlslcc is active.
//
//   Execution on the VM (VectorVM optimizer + runtime, generated inputs and cbuffer values):
//   VectorVMCompilerTest -hlsl=<path> -exec[=N]
//     Runs both compilations on the same data with N instances (default 256; 1 and 5 also run) and compares every
//     output register they write. Exit code 1 on a mismatch. With -dxc or -hlslcc, prints an input/output table instead.
//     -execprint=<n>      also print the first n instances of each compilation's inputs and outputs
//     -execseed=<n>       seed for the generated inputs and cbuffer values (default 1)
//     -exectol=<rel>      relative float tolerance (default 1e-4)
//     -execnonfinite      also feed +-INF, NaN, denormals and values at the runtime's 1e-8 div/rcp/rsq guards
//     -execdumpopt        also print each script as the VectorVM optimizer rewrote it (the code that actually runs)
//     -execparams=A=1,B=2;3;4   set cbuffer members instead of generated values (';' between vector components)
//     Outputs are only written for instances claimed with AcquireIndex(DataSet, true). Data interface calls are
//     replaced by stubs returning per-function constants; channels that change between two runs of the same bytecode
//     (rand) are reported as nondeterministic and not compared.
//   VectorVMCompilerTest -audit=<dir> -hlslcc -exec [-csv=<out>]
//     Adds the execution comparison per script and Exec_* CSV columns.
//
// Output:
//   Prints the VVM assembly string, op/register counts, constant table summary,
//   and external function table for each path that runs.  When both paths run,
//   a brief structural diff is shown at the end including a timing comparison.

#include "RequiredProgramMainCPPInclude.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"

#include "Async/ParallelFor.h"
#include "ShaderCompilerCore.h"
#include "ShaderCore.h"
#include "ShaderFormatVectorVM.h"
#include "VectorVMExecHarness.h"
#include "VectorVMTestCompile.h"

IMPLEMENT_APPLICATION(VectorVMCompilerTest, "VectorVMCompilerTest");

// Declared in VectorVMSemanticDiff.cpp
void PrintSemanticDiff(const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC);
void PrintChannelSlice(
    const FVectorVMCompilationOutput& HLSLcc,
    const FVectorVMCompilationOutput& DXC,
    int32 Dataset,
    int32 Channel,
    int32 Occurrence,
    const TCHAR* OutPath,
    const TCHAR* Type = TEXT("OutputDataFloat")
);

DEFINE_LOG_CATEGORY_STATIC(LogVMTest, Log, All);

// ---------------------------------------------------------------------------
// Timing
// ---------------------------------------------------------------------------

struct FCompileTimingStats
{
	double MinMs = 0.0;
	double AvgMs = 0.0;
	double MaxMs = 0.0;
	int32 Iters = 1;
};

static FCompileTimingStats ComputeTimingStats(const TArray<double>& TimesMs)
{
	FCompileTimingStats Stats;
	Stats.Iters = TimesMs.Num();
	if (Stats.Iters == 0)
	{
		return Stats;
	}

	Stats.MinMs = TimesMs[0];
	Stats.MaxMs = TimesMs[0];
	double Sum = 0.0;
	for (double T : TimesMs)
	{
		Stats.MinMs = FMath::Min(Stats.MinMs, T);
		Stats.MaxMs = FMath::Max(Stats.MaxMs, T);
		Sum += T;
	}
	Stats.AvgMs = Sum / Stats.Iters;
	return Stats;
}

static FString FormatTimingStats(const FCompileTimingStats& Stats)
{
	if (Stats.Iters <= 1)
	{
		return FString::Printf(TEXT("%.2f ms"), Stats.AvgMs);
	}
	return FString::Printf(TEXT("%.2f ms avg  (min=%.2f  max=%.2f  n=%d)"), Stats.AvgMs, Stats.MinMs, Stats.MaxMs, Stats.Iters);
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static void PrintSeparator(const TCHAR* Title)
{
	UE_LOGF(LogVMTest, Display, "");
	UE_LOGF(LogVMTest, Display, "========================================");
	UE_LOGF(LogVMTest, Display, "  %ls", Title);
	UE_LOGF(LogVMTest, Display, "========================================");
}

static void PrintCompilationOutput(const TCHAR* Label, const FVectorVMCompilationOutput& Out, const FCompileTimingStats& Timing)
{
	PrintSeparator(Label);

	UE_LOGF(LogVMTest, Display, "CompileTime        : %ls", *FormatTimingStats(Timing));
	UE_LOGF(LogVMTest, Display, "NumOps             : %u", Out.NumOps);
	UE_LOGF(LogVMTest, Display, "MaxTempRegisters   : %d", Out.MaxTempRegistersUsed);
	UE_LOGF(LogVMTest, Display, "InternalConstants  : %d", Out.InternalConstantOffsets.Num());
	UE_LOGF(LogVMTest, Display, "ExternalFunctions  : %d", Out.CalledVMFunctionTable.Num());

	if (Out.CalledVMFunctionTable.Num() > 0)
	{
		UE_LOGF(LogVMTest, Display, "");
		UE_LOGF(LogVMTest, Display, "External function table:");
		for (int32 i = 0; i < Out.CalledVMFunctionTable.Num(); ++i)
		{
			const FCalledVMFunction& F = Out.CalledVMFunctionTable[i];
			UE_LOGF(LogVMTest, Display, "  [%02d] %ls  inputs=%d  outputs=%d",
				i, *F.Name, F.InputParamLocations.Num(), F.NumOutputs);

			// Show per-slot input locations (R=register, C=constant).
			FString SlotStr;
			for (int32 s = 0; s < F.InputParamLocations.Num(); ++s)
			{
				if (s > 0)
				{
					SlotStr += TEXT(", ");
				}
				SlotStr += FString::Printf(TEXT("[%d]=%s"), s, F.InputParamLocations[s] ? TEXT("C") : TEXT("R"));
			}
			if (F.InputParamLocations.Num() > 0)
			{
				UE_LOGF(LogVMTest, Display, "       input slots: %ls", *SlotStr);
			}
		}
	}

	// Niagara reports each of these as a compile warning.
	for (const FVectorVMNonFiniteConstant& Constant : Out.NonFiniteConstants)
	{
		UE_LOGF(LogVMTest, Display, "NonFiniteConstant  : C[%d] = %ls, first read by op %d (opcode %d), stat scope %d",
			Constant.ConstantTableOffset, FMath::IsNaN(Constant.Value) ? TEXT("NaN") : TEXT("Inf"),
			Constant.FirstReadOpIndex, (int32)Constant.FirstReadOpCode, Constant.StatScopeIndex);
	}

	if (Out.AssemblyAsString.Len() > 0)
	{
		UE_LOGF(LogVMTest, Display, "");
		UE_LOGF(LogVMTest, Display, "Assembly:");

		// Split on newlines and log each line so the output isn't one giant blob.
		TArray<FString> Lines;
		Out.AssemblyAsString.ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogVMTest, Display, "  %ls", *Line);
		}
	}
}

static void PrintDiff(
    const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC, const FCompileTimingStats& HLSLccTiming, const FCompileTimingStats& DXCTiming
)
{
	PrintSeparator(TEXT("Structural diff  (HLSLcc vs DXC)"));

	auto Check = [](const TCHAR* Field, auto ValA, auto ValB)
	{
		bool bMatch = (ValA == ValB);
		UE_LOGF(LogVMTest, Display, "  %-22ls HLSLcc=%-6ls  DXC=%-6ls  %ls",
			Field,
			*FString::Printf(TEXT("%s"), *LexToString(ValA)),
			*FString::Printf(TEXT("%s"), *LexToString(ValB)),
			bMatch ? TEXT("[ok]") : TEXT("[MISMATCH]"));
		return bMatch;
	};

	// Timing comparison (informational only - does not affect bAllOk).
	{
		const double Ratio = (DXCTiming.AvgMs > 0.0) ? (HLSLccTiming.AvgMs / DXCTiming.AvgMs) : 0.0;
		UE_LOGF(LogVMTest, Display, "  %-22ls HLSLcc=%-14ls  DXC=%-14ls  DXC is %.2fx %ls",
			TEXT("CompileTime"),
			*FormatTimingStats(HLSLccTiming),
			*FormatTimingStats(DXCTiming),
			(Ratio >= 1.0) ? Ratio : (Ratio > 0.0 ? 1.0 / Ratio : 0.0),
			(Ratio >= 1.0) ? TEXT("faster") : TEXT("slower"));
	}

	bool bAllOk = true;
	bAllOk &= Check(TEXT("NumOps"), HLSLcc.NumOps, DXC.NumOps);
	bAllOk &= Check(TEXT("MaxTempRegisters"), HLSLcc.MaxTempRegistersUsed, DXC.MaxTempRegistersUsed);
	bAllOk &= Check(TEXT("ConstantCount"), HLSLcc.InternalConstantOffsets.Num(), DXC.InternalConstantOffsets.Num());
	bAllOk &= Check(TEXT("FunctionCount"), HLSLcc.CalledVMFunctionTable.Num(), DXC.CalledVMFunctionTable.Num());

	// Per-function comparison.
	const int32 NumFuncs = FMath::Min(HLSLcc.CalledVMFunctionTable.Num(), DXC.CalledVMFunctionTable.Num());
	for (int32 i = 0; i < NumFuncs; ++i)
	{
		const FCalledVMFunction& FH = HLSLcc.CalledVMFunctionTable[i];
		const FCalledVMFunction& FD = DXC.CalledVMFunctionTable[i];
		const bool bNameOk = (FH.Name == FD.Name);
		const bool bInputsOk = (FH.InputParamLocations == FD.InputParamLocations);
		const bool bOutputsOk = (FH.NumOutputs == FD.NumOutputs);
		const bool bFuncOk = bNameOk && bInputsOk && bOutputsOk;
		bAllOk &= bFuncOk;

		UE_LOGF(LogVMTest, Display,
			"  Function[%02d]  name='%ls'  inputs=%d  outputs=%d  %ls",
			i, *FH.Name, FH.InputParamLocations.Num(), FH.NumOutputs,
			bFuncOk ? TEXT("[ok]") : TEXT("[MISMATCH]"));

		if (!bNameOk)
		{
			UE_LOGF(LogVMTest, Display,
				"    name:    HLSLcc='%ls'  DXC='%ls'  [MISMATCH]",
				*FH.Name, *FD.Name);
		}
		if (!bOutputsOk)
		{
			UE_LOGF(LogVMTest, Display,
				"    outputs: HLSLcc=%d  DXC=%d  [MISMATCH]",
				FH.NumOutputs, FD.NumOutputs);
		}

		// Per-slot input location comparison (R=register, C=constant).
		const int32 NumSlots = FMath::Max(FH.InputParamLocations.Num(), FD.InputParamLocations.Num());
		for (int32 s = 0; s < NumSlots; ++s)
		{
			const bool bHValid = (s < FH.InputParamLocations.Num());
			const bool bDValid = (s < FD.InputParamLocations.Num());
			const TCHAR* HLoc = bHValid ? (FH.InputParamLocations[s] ? TEXT("C") : TEXT("R")) : TEXT("?");
			const TCHAR* DLoc = bDValid ? (FD.InputParamLocations[s] ? TEXT("C") : TEXT("R")) : TEXT("?");
			const bool bSlotOk = bHValid && bDValid && (FH.InputParamLocations[s] == FD.InputParamLocations[s]);
			UE_LOGF(LogVMTest, Display,
				"    input[%d]: HLSLcc=%ls  DXC=%ls  %ls",
				s, HLoc, DLoc,
				bSlotOk ? TEXT("[ok]") : TEXT("[MISMATCH]"));
		}
	}

	// Bytecode identity is informational - register allocation may differ.
	const bool bBytecodeMatch = (HLSLcc.ByteCode == DXC.ByteCode);
	UE_LOGF(LogVMTest, Display, "  %-22ls %ls",
		TEXT("ByteCode"),
		bBytecodeMatch ? TEXT("[byte-identical]") : TEXT("[differs (may still be semantically equivalent)]"));

	UE_LOGF(LogVMTest, Display, "");
	if (bAllOk)
	{
		UE_LOGF(LogVMTest, Display, "Result: STRUCTURALLY EQUIVALENT");
	}
	else
	{
		UE_LOGF(LogVMTest, Display, "Result: STRUCTURAL MISMATCH - investigate differences above");
	}
}

/** Resolve an absolute on-disk shader path back to its virtual shader path.
 *
 *  Iterates over all registered shader source directory mappings (virtual->real)
 *  and returns the virtual path if the file lives under one of the real directories.
 *  Returns an empty string if no mapping covers the file.
 */
static FString ResolveVirtualShaderPath(const FString& AbsFilePath)
{
	const TMap<FString, FString>& Mappings = AllShaderSourceDirectoryMappings();
	for (const TPair<FString, FString>& Mapping : Mappings)
	{
		// Normalize the real dir: ensure it ends with '/'.
		FString RealDir = Mapping.Value;
		if (!RealDir.EndsWith(TEXT("/")))
		{
			RealDir += TEXT("/");
		}

		FString NormalizedFile = AbsFilePath;
		FPaths::NormalizeFilename(NormalizedFile);

		if (NormalizedFile.StartsWith(RealDir, ESearchCase::IgnoreCase))
		{
			// Build virtual path: VirtualPrefix + relative portion.
			const FString Relative = NormalizedFile.RightChop(RealDir.Len());
			return Mapping.Key + TEXT("/") + Relative;
		}
	}
	return FString();
}

/** Build a FShaderCompilerInput pointed at a real file on disk.
 *
 *  If the file lives inside a registered shader source directory (e.g. the
 *  Niagara plugin shaders folder), its canonical virtual path is used directly
 *  and all relative #includes within it resolve naturally through the VFS.
 *
 *  For files outside any mapped directory (hand-crafted test shaders, copies
 *  in a temp folder, etc.) the file content is registered under the synthetic
 *  virtual path "/VectorVMTest/<filename>".  In that case #include directives
 *  that reference files in other virtual paths will only resolve if those paths
 *  are mounted; files that reference sibling files will not resolve unless
 *  those siblings are also in the temp directory.  For full-fidelity replay of
 *  real Niagara scripts, use -generated= mode (see usage comment at top of file).
 *
 *  @param GeneratedHlslPath  Optional path to a Niagara-generated HLSL file that
 *                            should be injected as /Engine/Generated/NiagaraEmitterInstance.ush.
 *                            When non-empty, HlslPath must point to
 *                            NiagaraEmitterInstanceShader.usf (or another template
 *                            that #includes that generated path). The generated code
 *                            does not define VVM_EXTERN_BEGIN/END, so another template
 *                            must include /Engine/Public/VectorVM.ush before it.
 */
static FShaderCompilerInput MakeShaderCompilerInput(
    const FString& HlslPath, const FString& EntryPoint, bool bForDXC, const FString& GeneratedHlslPath = FString()
)
{
	FShaderCompilerInput Input;

	if (!GeneratedHlslPath.IsEmpty())
	{
		// Generated mode: inject the Niagara-generated HLSL at the well-known
		// virtual path that NiagaraEmitterInstanceShader.usf #includes.
		FString GeneratedContent;
		FFileHelper::LoadFileToString(GeneratedContent, *GeneratedHlslPath);
		Input.Environment.IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/NiagaraEmitterInstance.ush"), MoveTemp(GeneratedContent));
		UE_LOGF(LogVMTest, Display, "Generated HLSL : %ls -> /Engine/Generated/NiagaraEmitterInstance.ush", *GeneratedHlslPath);
	}

	// Try to resolve the file to a canonical virtual shader path first.
	FString NormalizedPath = HlslPath;
	FPaths::NormalizeFilename(NormalizedPath);
	FString VirtualPath = ResolveVirtualShaderPath(NormalizedPath);

	if (VirtualPath.IsEmpty())
	{
		// File is outside all mapped directories - register its content inline.
		VirtualPath = TEXT("/VectorVMTest/") + FPaths::GetCleanFilename(HlslPath);
		FString FileContent;
		FFileHelper::LoadFileToString(FileContent, *HlslPath);
		Input.Environment.IncludeVirtualPathToContentsMap.Add(VirtualPath, MoveTemp(FileContent));
		UE_LOGF(LogVMTest, Display, "Virtual path   : %ls  (synthetic - inline content)", *VirtualPath);
	}
	else
	{
		UE_LOGF(LogVMTest, Display, "Virtual path   : %ls  (resolved from VFS mapping)", *VirtualPath);
	}

	Input.VirtualSourceFilePath = VirtualPath;
	Input.EntryPointName = EntryPoint;
	Input.DebugGroupName = FPaths::GetBaseFilename(HlslPath);
	Input.ShaderFormat = FName(bForDXC ? TEXT("VVM_DXC") : TEXT("VVM_1_0"));

	// FShaderTarget is a packed bitfield - must be explicitly initialised or
	// Platform is garbage, failing the SP_NumPlatforms bounds check in ShaderCore.
	// VectorVM produces CPU bytecode and is platform-agnostic; SP_PCD3D_SM5 is
	// the conventional default used by the real Niagara compilation pipeline.
	Input.Target = FShaderTarget(SF_Vertex, SP_PCD3D_SM5);

	// Mirror the defines set by FShaderFormatVectorVM::ModifyShaderCompilerInput
	// and NiagaraCompiler when building a VM simulation shader.
	if (bForDXC)
	{
		Input.Environment.SetDefine(TEXT("COMPILER_DXC"), 1);
		// GLSL-compatibility type aliases (must match ShaderFormatVectorVM.cpp).
		Input.Environment.SetDefine(TEXT("vec2"), TEXT("float2"));
		Input.Environment.SetDefine(TEXT("vec3"), TEXT("float3"));
		Input.Environment.SetDefine(TEXT("vec4"), TEXT("float4"));
	}
	else
	{
		Input.Environment.SetDefine(TEXT("COMPILER_HLSLCC"), 1);
	}
	Input.Environment.SetDefine(TEXT("COMPILER_VECTORVM"), 1);
	Input.Environment.SetDefine(TEXT("VM_SIMULATION"), 1); // matches the defines NiagaraCompiler sets for VM compiles
	Input.Environment.SetDefine(TEXT("VECTORVM_PROFILE"), 1);
	Input.Environment.SetDefine(TEXT("FORCE_FLOATS"), 1u);

	// Match ModifyShaderCompilerInput flag adjustments.
	Input.Environment.CompilerFlags.Remove(CFLAG_RemoveDeadCode);
	Input.Environment.CompilerFlags.Add(CFLAG_DisableSourceStripping);

	return Input;
}

// ---------------------------------------------------------------------------
// Audit mode  (-audit=<dir>)
// ---------------------------------------------------------------------------

struct FAuditScriptResult
{
	FString RelativePath; // e.g. "12345678/MyEmitter/SpawnScript.usf"
	bool bDXCPassed = false;
	bool bHLSLccPassed = false;
	bool bHLSLccRan = false;
	FString DXCError; // First error line on failure
	FString HLSLccError;
	uint32 DXCNumOps = 0;
	int32 DXCMaxTempRegs = 0;
	int32 DXCInternalConsts = 0;
	int32 DXCFunctionCount = 0;
	double DXCTimeMs = 0.0;
	uint32 HLSLccNumOps = 0;
	int32 HLSLccMaxTempRegs = 0;
	int32 HLSLccInternalConsts = 0;
	int32 HLSLccFunctionCount = 0;
	double HLSLccTimeMs = 0.0;
	// -exec: both compilations executed on the VM and their outputs compared.
	bool bExecRan = false;
	FString ExecStatus; // PASS, MISMATCH, ERROR, or SKIP (a compile failed)
	int32 ExecChannels = 0;
	int32 ExecMismatched = 0;
	int32 ExecNondeterministic = 0;
	int32 ExecExternalFunctions = 0;
	FString ExecDetail; // first mismatch or the error
};

/** Extract the first non-empty error line from a compiler error string. */
static FString FirstErrorLine(const FString& Errors)
{
	TArray<FString> Lines;
	Errors.ParseIntoArrayLines(Lines, /*bCullEmpty=*/true);
	for (const FString& L : Lines)
	{
		if (L.Contains(TEXT("error")) || L.Contains(TEXT("Error")) || L.Len() > 0)
		{
			return L.Left(200);
		}
	}
	return Errors.Left(200);
}

static int32 RunAuditMode(
    const FString& AuditDir,
    bool bRunHLSLcc,
    const FString& NiagaraShaderUsf,
    const FString& EntryPoint,
    const FString& DumpDir,
    const FString& FailsDumpDir,
    const FString& CsvPath,
    int32 RangeStart = 0,
    int32 RangeCount = 0,
    bool bRunParallel = false,
    const FVMExecOptions* ExecOptions = nullptr
)
{
	// Collect all .usf files recursively under AuditDir.
	TArray<FString> UsfsFound;
	IFileManager::Get().FindFilesRecursive(UsfsFound, *AuditDir, TEXT("*.usf"), /*bFiles=*/true, /*bDirs=*/false, /*bClear=*/false);

	if (UsfsFound.IsEmpty())
	{
		UE_LOGF(LogVMTest, Error, "No .usf files found under: %ls", *AuditDir);
		UE_LOGF(LogVMTest, Error, "Run NiagaraDumpBytecodeCommandlet with -HLSL to generate them.");
		return 1;
	}

	// Sort for deterministic output order (must match the order used by audit_parallel scripts).
	UsfsFound.Sort();

	const int32 TotalScripts = UsfsFound.Num();

	// Apply -range=Start,Count slicing for parallel batch runs.
	if (RangeCount > 0)
	{
		const int32 ClampedStart = FMath::Clamp(RangeStart, 0, TotalScripts);
		const int32 ClampedEnd = FMath::Min(ClampedStart + RangeCount, TotalScripts);
		TArray<FString> Sliced(UsfsFound.GetData() + ClampedStart, ClampedEnd - ClampedStart);
		UsfsFound = MoveTemp(Sliced);
	}

	UE_LOGF(LogVMTest, Display, "");
	UE_LOGF(LogVMTest, Display, "Audit directory : %ls", *AuditDir);
	UE_LOGF(LogVMTest, Display, "Scripts total   : %d", TotalScripts);
	if (RangeCount > 0)
	{
		UE_LOGF(LogVMTest, Display, "Range           : [%d, %d)  (%d scripts)",
			FMath::Clamp(RangeStart, 0, TotalScripts),
			FMath::Min(RangeStart + RangeCount, TotalScripts),
			UsfsFound.Num());
	}
	// Parallel mode is disabled if HLSLcc is requested (HLSLcc compilation is not
	// thread-safe and there is no value in mixing serial+parallel paths).
	const bool bEffectiveParallel = bRunParallel && !bRunHLSLcc;

	UE_LOGF(LogVMTest, Display, "Scripts this run: %d", UsfsFound.Num());
	UE_LOGF(LogVMTest, Display, "Paths           : DXC%ls%ls",
		bRunHLSLcc        ? TEXT(" + HLSLcc") : TEXT(""),
		bEffectiveParallel ? TEXT(" [parallel]") : TEXT(""));

	TArray<FAuditScriptResult> Results;
	Results.SetNum(UsfsFound.Num());

	auto ProcessScript = [&](int32 Idx)
	{
		const FString& AbsPath = UsfsFound[Idx];

		// Compute relative path for display.
		FString RelPath = AbsPath;
		FPaths::MakePathRelativeTo(RelPath, *(AuditDir + TEXT("/")));

		if (!bEffectiveParallel)
		{
			UE_LOGF(LogVMTest, Display, "");
			UE_LOGF(LogVMTest, Display, "[%d/%d] %ls", Idx + 1, UsfsFound.Num(), *RelPath);
		}

		FAuditScriptResult& R = Results[Idx];
		R.RelativePath = RelPath;

		FVectorVMCompilationOutput DXCOut;
		FVectorVMCompilationOutput HLSLccOut;

		// -- DXC --
		{
			FShaderCompilerInput Input = MakeShaderCompilerInput(NiagaraShaderUsf, EntryPoint, /*bForDXC=*/true, AbsPath);

			if (!DumpDir.IsEmpty())
			{
				// Mirror directory structure inside DumpDir.
				FString ScriptDumpDir = FPaths::Combine(DumpDir, FPaths::GetPath(RelPath));
				IFileManager::Get().MakeDirectory(*ScriptDumpDir, /*bTree=*/true);
				Input.DumpDebugInfoPath = ScriptDumpDir;
			}

			FVectorVMCompilationOutput& Out = DXCOut;
			const double DXCt0 = FPlatformTime::Seconds();
			R.bDXCPassed = TestCompileVectorVMShaderDXC(Input, Out);
			R.DXCTimeMs = (FPlatformTime::Seconds() - DXCt0) * 1000.0;
			R.DXCNumOps = Out.NumOps;
			R.DXCMaxTempRegs = Out.MaxTempRegistersUsed;
			R.DXCInternalConsts = Out.InternalConstantOffsets.Num();
			R.DXCFunctionCount = Out.CalledVMFunctionTable.Num();
			if (!R.bDXCPassed)
			{
				R.DXCError = FirstErrorLine(Out.Errors);
				UE_LOGF(LogVMTest, Warning, "  DXC  : FAILED - %ls", *R.DXCError);

				// -dumpfails: re-run with DumpDebugInfoPath set so DumpSpirvDisassembly
				// writes dxc_spirv.disasm alongside whatever partial VVM assembly exists.
				if (!FailsDumpDir.IsEmpty())
				{
					FString ScriptFailDir = FPaths::Combine(FailsDumpDir, FPaths::GetPath(RelPath));
					IFileManager::Get().MakeDirectory(*ScriptFailDir, /*bTree=*/true);

					FShaderCompilerInput DebugInput = MakeShaderCompilerInput(NiagaraShaderUsf, EntryPoint, /*bForDXC=*/true, AbsPath);
					DebugInput.DumpDebugInfoPath = ScriptFailDir;

					FVectorVMCompilationOutput DebugOut;
					TestCompileVectorVMShaderDXC(DebugInput, DebugOut);

					if (DebugOut.AssemblyAsString.Len() > 0)
					{
						FString BaseName = FPaths::GetBaseFilename(RelPath);
						FString AsmPath = FPaths::Combine(ScriptFailDir, BaseName + TEXT("_dxc_partial.txt"));
						FFileHelper::SaveStringToFile(DebugOut.AssemblyAsString, *AsmPath);
					}
				}
			}
			else
			{
				UE_LOGF(LogVMTest, Display, "  DXC  : ok  ops=%u", R.DXCNumOps);
				if (!DumpDir.IsEmpty() && Out.AssemblyAsString.Len() > 0)
				{
					FString BaseName = FPaths::GetBaseFilename(RelPath);
					FString AsmPath = FPaths::Combine(DumpDir, FPaths::GetPath(RelPath), BaseName + TEXT("_dxc.txt"));
					FFileHelper::SaveStringToFile(Out.AssemblyAsString, *AsmPath);
				}
			}
		}

		// -- HLSLcc (optional) --
		if (bRunHLSLcc)
		{
			R.bHLSLccRan = true;
			FShaderCompilerInput Input = MakeShaderCompilerInput(NiagaraShaderUsf, EntryPoint, /*bForDXC=*/false, AbsPath);

			FVectorVMCompilationOutput& Out = HLSLccOut;
			const double HLSLcct0 = FPlatformTime::Seconds();
			R.bHLSLccPassed = TestCompileVectorVMShader(Input, Out, /*bSkipBackendOptimizations=*/false);
			R.HLSLccTimeMs = (FPlatformTime::Seconds() - HLSLcct0) * 1000.0;
			R.HLSLccNumOps = Out.NumOps;
			R.HLSLccMaxTempRegs = Out.MaxTempRegistersUsed;
			R.HLSLccInternalConsts = Out.InternalConstantOffsets.Num();
			R.HLSLccFunctionCount = Out.CalledVMFunctionTable.Num();
			if (!R.bHLSLccPassed)
			{
				R.HLSLccError = FirstErrorLine(Out.Errors);
				UE_LOGF(LogVMTest, Warning, "  HLSLcc: FAILED - %ls", *R.HLSLccError);
			}
			else
			{
				UE_LOGF(LogVMTest, Display, "  HLSLcc: ok  ops=%u%ls",
					R.HLSLccNumOps,
					(R.bDXCPassed && R.HLSLccNumOps != R.DXCNumOps)
						? *FString::Printf(TEXT("  (DXC=%u, delta=%+d)"),
							R.DXCNumOps, (int32)R.DXCNumOps - (int32)R.HLSLccNumOps)
						: TEXT(""));
				if (!DumpDir.IsEmpty() && Out.AssemblyAsString.Len() > 0)
				{
					FString BaseName = FPaths::GetBaseFilename(RelPath);
					FString AsmPath = FPaths::Combine(DumpDir, FPaths::GetPath(RelPath), BaseName + TEXT("_hlslcc.txt"));
					FFileHelper::SaveStringToFile(Out.AssemblyAsString, *AsmPath);
				}
			}
		}

		// -- Execution comparison (optional, needs both compilations) --
		if (ExecOptions != nullptr)
		{
			R.bExecRan = true;
			if (!R.bDXCPassed || !R.bHLSLccPassed)
			{
				R.ExecStatus = TEXT("SKIP");
			}
			else
			{
				uint32 CbufferBytes = 0;
				FString LayoutError;
				FString PreprocessedSource;
				const FShaderCompilerInput LayoutInput = MakeShaderCompilerInput(NiagaraShaderUsf, EntryPoint, /*bForDXC=*/true, AbsPath);
				if (!TestGetVectorVMCbufferByteSize(LayoutInput, CbufferBytes, LayoutError, &PreprocessedSource))
				{
					R.ExecStatus = TEXT("ERROR");
					R.ExecDetail = TEXT("cbuffer layout: ") + LayoutError;
				}
				else
				{
					const FVMExecDataTypes Types = ParseVMExecDataTypes(PreprocessedSource, CbufferBytes);
					const FVMExecResult Exec = ExecCompareVectorVM(HLSLccOut, TEXT("HLSLcc"), DXCOut, TEXT("DXC"), CbufferBytes, Types, *ExecOptions);
					R.ExecChannels = Exec.NumChannels;
					R.ExecMismatched = Exec.NumMismatched;
					R.ExecNondeterministic = Exec.NumNondeterministic;
					R.ExecExternalFunctions = Exec.NumExternalFunctions;
					if (!Exec.bExecuted)
					{
						R.ExecStatus = TEXT("ERROR");
						R.ExecDetail = Exec.Error;
					}
					else
					{
						R.ExecStatus = Exec.Passed() ? TEXT("PASS") : TEXT("MISMATCH");
						TArray<FString> ReportLines;
						Exec.Report.ParseIntoArrayLines(ReportLines);
						for (const FString& Line : ReportLines)
						{
							if (Line.Contains(TEXT("MISMATCH"), ESearchCase::CaseSensitive) || Line.Contains(TEXT("WARNING"), ESearchCase::CaseSensitive))
							{
								R.ExecDetail = Line.TrimStartAndEnd().Left(300);
								break;
							}
						}
					}
				}
			}
			UE_LOGF(LogVMTest, Display, "  Exec : %ls  channels=%d mismatched=%d nondeterministic=%d%ls%ls", *R.ExecStatus, R.ExecChannels, R.ExecMismatched,
				R.ExecNondeterministic, R.ExecDetail.IsEmpty() ? TEXT("") : TEXT("  "), *R.ExecDetail);
		}
	}; // end ProcessScript

	if (bEffectiveParallel)
	{
		ParallelFor(UsfsFound.Num(), ProcessScript);
	}
	else
	{
		for (int32 Idx = 0; Idx < UsfsFound.Num(); ++Idx)
		{
			ProcessScript(Idx);
		}
	}

	// -----------------------------------------------------------------------
	// Summary
	// -----------------------------------------------------------------------

	const int32 Total = Results.Num();
	int32 DXCPass = 0;
	int32 DXCFail = 0;
	int32 HLSLccPass = 0;
	int32 HLSLccFail = 0;
	int32 BothPass = 0;
	int32 DXCOnlyFail = 0;

	for (const FAuditScriptResult& R : Results)
	{
		if (R.bDXCPassed)
		{
			++DXCPass;
		}
		else
		{
			++DXCFail;
		}
		if (R.bHLSLccRan)
		{
			if (R.bHLSLccPassed)
			{
				++HLSLccPass;
			}
			else
			{
				++HLSLccFail;
			}
			if (R.bDXCPassed && R.bHLSLccPassed)
			{
				++BothPass;
			}
			if (!R.bDXCPassed && R.bHLSLccPassed)
			{
				++DXCOnlyFail;
			}
		}
	}

	int32 ExecPass = 0;
	int32 ExecMismatch = 0;
	int32 ExecError = 0;
	int32 ExecSkip = 0;
	for (const FAuditScriptResult& R : Results)
	{
		if (!R.bExecRan)
		{
			continue;
		}
		ExecPass += R.ExecStatus == TEXT("PASS") ? 1 : 0;
		ExecMismatch += R.ExecStatus == TEXT("MISMATCH") ? 1 : 0;
		ExecError += R.ExecStatus == TEXT("ERROR") ? 1 : 0;
		ExecSkip += R.ExecStatus == TEXT("SKIP") ? 1 : 0;
	}

	PrintSeparator(TEXT("Audit Summary"));

	UE_LOGF(LogVMTest, Display, "  Total scripts : %d", Total);
	UE_LOGF(LogVMTest, Display, "  DXC  passed   : %d / %d", DXCPass, Total);
	UE_LOGF(LogVMTest, Display, "  DXC  failed   : %d / %d", DXCFail, Total);
	if (bRunHLSLcc)
	{
		UE_LOGF(LogVMTest, Display, "  HLSLcc passed : %d / %d", HLSLccPass, Total);
		UE_LOGF(LogVMTest, Display, "  HLSLcc failed : %d / %d", HLSLccFail, Total);
		UE_LOGF(LogVMTest, Display, "  Both   passed : %d / %d", BothPass, Total);
		UE_LOGF(LogVMTest, Display, "  DXC-only fail : %d / %d  (HLSLcc ok, DXC broken)", DXCOnlyFail, Total);
	}
	if (ExecOptions != nullptr)
	{
		UE_LOGF(LogVMTest, Display, "  Exec pass     : %d / %d", ExecPass, Total);
		UE_LOGF(LogVMTest, Display, "  Exec mismatch : %d / %d", ExecMismatch, Total);
		UE_LOGF(LogVMTest, Display, "  Exec error    : %d / %d", ExecError, Total);
		UE_LOGF(LogVMTest, Display, "  Exec skipped  : %d / %d  (a compile failed)", ExecSkip, Total);
	}
	if (DXCFail > 0)
	{
		UE_LOGF(LogVMTest, Display, "");
		UE_LOGF(LogVMTest, Display, "  DXC failures:");
		for (const FAuditScriptResult& R : Results)
		{
			if (!R.bDXCPassed)
			{
				UE_LOGF(LogVMTest, Display, "    FAIL  %ls", *R.RelativePath);
				if (!R.DXCError.IsEmpty())
				{
					UE_LOGF(LogVMTest, Display, "          %ls", *R.DXCError);
				}
			}
		}
	}

	if (bRunHLSLcc && HLSLccFail > 0)
	{
		UE_LOGF(LogVMTest, Display, "");
		UE_LOGF(LogVMTest, Display, "  HLSLcc failures (unexpected - scripts came from HLSLcc compilation):");
		for (const FAuditScriptResult& R : Results)
		{
			if (R.bHLSLccRan && !R.bHLSLccPassed)
			{
				UE_LOGF(LogVMTest, Display, "    FAIL  %ls", *R.RelativePath);
				if (!R.HLSLccError.IsEmpty())
				{
					UE_LOGF(LogVMTest, Display, "          %ls", *R.HLSLccError);
				}
			}
		}
	}

	UE_LOGF(LogVMTest, Display, "");
	if (DXCFail == 0)
	{
		UE_LOGF(LogVMTest, Display, "Result: ALL SCRIPTS PASSED DXC COMPILATION");
	}
	else
	{
		UE_LOGF(LogVMTest, Display, "Result: %d SCRIPT(S) FAILED DXC COMPILATION", DXCFail);
	}

	// -----------------------------------------------------------------------
	// CSV output  (-csv=<path>)
	// -----------------------------------------------------------------------
	if (!CsvPath.IsEmpty())
	{
		FString Csv = TEXT("Script,DXC_Pass,DXC_NumOps,DXC_MaxTempRegs,DXC_InternalConsts,DXC_FunctionCount,DXC_TimeMs,DXC_Error");
		if (bRunHLSLcc)
		{
			Csv += TEXT(",HLSLcc_Pass,HLSLcc_NumOps,HLSLcc_MaxTempRegs,HLSLcc_InternalConsts,HLSLcc_FunctionCount,HLSLcc_TimeMs,HLSLcc_Error");
		}
		if (ExecOptions != nullptr)
		{
			Csv += TEXT(",Exec_Status,Exec_Channels,Exec_Mismatched,Exec_Nondeterministic,Exec_ExtFunctions,Exec_Detail");
		}
		Csv += TEXT("\n");

		for (const FAuditScriptResult& R : Results)
		{
			// Wrap field in quotes if it contains commas or quotes.
			auto CsvField = [](const FString& S) -> FString
			{
				if (!S.Contains(TEXT(",")) && !S.Contains(TEXT("\"")))
				{
					return S;
				}
				return TEXT("\"") + S.Replace(TEXT("\""), TEXT("\"\"")) + TEXT("\"");
			};

			Csv += FString::Printf(
			    TEXT("%s,%d,%u,%d,%d,%d,%.2f,%s"),
			    *CsvField(R.RelativePath),
			    R.bDXCPassed ? 1 : 0,
			    R.DXCNumOps,
			    R.DXCMaxTempRegs,
			    R.DXCInternalConsts,
			    R.DXCFunctionCount,
			    R.DXCTimeMs,
			    *CsvField(R.DXCError)
			);

			if (bRunHLSLcc)
			{
				Csv += FString::Printf(
				    TEXT(",%d,%u,%d,%d,%d,%.2f,%s"),
				    R.bHLSLccPassed ? 1 : 0,
				    R.HLSLccNumOps,
				    R.HLSLccMaxTempRegs,
				    R.HLSLccInternalConsts,
				    R.HLSLccFunctionCount,
				    R.HLSLccTimeMs,
				    *CsvField(R.HLSLccError)
				);
			}
			if (ExecOptions != nullptr)
			{
				Csv += FString::Printf(TEXT(",%s,%d,%d,%d,%d,%s"), *R.ExecStatus, R.ExecChannels, R.ExecMismatched, R.ExecNondeterministic,
					R.ExecExternalFunctions, *CsvField(R.ExecDetail));
			}
			Csv += TEXT("\n");
		}

		if (FFileHelper::SaveStringToFile(Csv, *CsvPath))
		{
			UE_LOGF(LogVMTest, Display, "CSV written: %ls", *CsvPath);
		}
		else
		{
			UE_LOGF(LogVMTest, Error, "Failed to write CSV: %ls", *CsvPath);
		}
	}

	return (DXCFail > 0 || ExecMismatch > 0 || ExecError > 0) ? 1 : 0;
}

// ---------------------------------------------------------------------------
// Entry point
// ---------------------------------------------------------------------------

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope TaskTagScope(ETaskTag::EGameThread);
	ON_SCOPE_EXIT
	{
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	if (int32 Ret = GEngineLoop.PreInit(ArgC, ArgV))
	{
		return Ret;
	}

	// ShaderConductor (DXC) is a delay-loaded DLL.  When running from a non-staged
	// location (e.g. Engine/Binaries/Win64/) the loader won't find it automatically.
	// Explicitly add the ThirdParty directory so Windows can resolve the DLL before
	// the first ShaderConductor call is made.
	{
		const FString SCDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries/ThirdParty/ShaderConductor/Win64")));
		if (FPaths::DirectoryExists(SCDir))
		{
			FPlatformProcess::AddDllDirectory(*SCDir);
		}
	}

	// Explicitly start modules that GEngineLoop.PreInit does not load in a
	// minimal program, then initialize the shader hash cache.
	//
	// Order matters:
	//   1. RenderCore            - declares GShaderHashCache and the virtual shader VFS.
	//   2. ShaderCompilerCommon  - registers the HLSLcc file-load callback.
	//   3. ShaderPreprocessor    - provides IShaderPreprocessModule / stb preprocessor.
	//   4. ShaderFormatVectorVM  - must be loaded BEFORE InitializeShaderHashCache so
	//                             the wildcard scan finds it and registers VVM_1_0/VVM_DXC
	//                             platform include directories.
	//   5. InitializeShaderHashCache() - enumerates all IShaderFormat modules and sets
	//                             bInitialized = true on GShaderHashCache.
	FModuleManager::Get().LoadModule(TEXT("RenderCore"));
	FModuleManager::Get().LoadModule(TEXT("ShaderCompilerCommon"));
	FModuleManager::Get().LoadModule(TEXT("ShaderPreprocessor"));
	FModuleManager::Get().LoadModule(TEXT("ShaderFormatVectorVM"));

	// Register virtual shader directory mappings.  LaunchEngineLoop normally
	// does this inside Init(); we must do it manually for this minimal program.
	// AddShaderSourceDirectoryMapping requires absolute paths.
	auto MapShaderDir = [](const FString& VirtualPath, const FString& RealPath)
	{
		const FString AbsPath = FPaths::ConvertRelativePathToFull(RealPath);
		if (FPaths::DirectoryExists(AbsPath))
		{
			AddShaderSourceDirectoryMapping(VirtualPath, AbsPath);
		}
		else
		{
			UE_LOGF(LogVMTest, Warning, "Shader dir not found, skipping mapping %ls -> %ls", *VirtualPath, *AbsPath);
		}
	};

	MapShaderDir(TEXT("/Engine"), FPaths::Combine(FPaths::EngineDir(), TEXT("Shaders")));
	MapShaderDir(TEXT("/Plugin/FX/Niagara"), FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("FX/Niagara/Shaders")));

	InitializeShaderHashCache();

	// -------------------------------------------------------------------------
	// Parse command line
	// -------------------------------------------------------------------------

	FString EntryPoint = TEXT("SimulateMain");
	FParse::Value(FCommandLine::Get(), TEXT("-entry="), EntryPoint);

	const bool bRunDXCFlag    = FParse::Param(FCommandLine::Get(), TEXT("dxc"));
	const bool bRunHLSLccFlag = FParse::Param(FCommandLine::Get(), TEXT("hlslcc"));

	// -dump=<dir>  writes assembly text files to the given directory.
	FString DumpDir;
	FParse::Value(FCommandLine::Get(), TEXT("-dump="), DumpDir);
	if (!DumpDir.IsEmpty())
	{
		DumpDir = FPaths::ConvertRelativePathToFull(DumpDir);
		IFileManager::Get().MakeDirectory(*DumpDir, /*bTree=*/true);
	}

	// -dumpfails=<dir>  same as -dump= but only writes debug files for FAILING scripts.
	FString FailsDumpDir;
	FParse::Value(FCommandLine::Get(), TEXT("-dumpfails="), FailsDumpDir);
	if (!FailsDumpDir.IsEmpty())
	{
		FailsDumpDir = FPaths::ConvertRelativePathToFull(FailsDumpDir);
		IFileManager::Get().MakeDirectory(*FailsDumpDir, /*bTree=*/true);
	}

	// -exec[=N]: run the bytecode on the VM. With both compilers: compare outputs; with one: print an input/output table.
	FVMExecOptions ExecOptions;
	const bool bExec = FParse::Value(FCommandLine::Get(), TEXT("-exec="), ExecOptions.NumInstances) || FParse::Param(FCommandLine::Get(), TEXT("exec"));
	ExecOptions.NumInstances = FMath::Clamp(ExecOptions.NumInstances, 1, 1 << 20);
	FParse::Value(FCommandLine::Get(), TEXT("-execseed="), ExecOptions.Seed);
	FParse::Value(FCommandLine::Get(), TEXT("-exectol="), ExecOptions.RelTolerance);
	FParse::Value(FCommandLine::Get(), TEXT("-execprint="), ExecOptions.NumPrintedInstances);
	ExecOptions.bNonFiniteInputs = FParse::Param(FCommandLine::Get(), TEXT("execnonfinite"));
	ExecOptions.bDumpOptimizedScript = FParse::Param(FCommandLine::Get(), TEXT("execdumpopt"));
	{
		FString ParamList;
		if (FParse::Value(FCommandLine::Get(), TEXT("-execparams="), ParamList, /*bShouldStopOnSeparator=*/false))
		{
			TArray<FString> Assignments;
			ParamList.ParseIntoArray(Assignments, TEXT(","));
			for (const FString& Assignment : Assignments)
			{
				FString Name;
				FString Value;
				if (Assignment.Split(TEXT("="), &Name, &Value))
				{
					ExecOptions.ParameterOverrides.Add(Name.TrimStartAndEnd(), Value.TrimStartAndEnd());
				}
			}
		}
	}

	// -audit=<dir>: batch mode - compile all .usf files from NiagaraDumpBytecodeCommandlet.
	// Branches into RunAuditMode() and exits; does not proceed to single-file logic below.
	{
		FString AuditDir;
		if (FParse::Value(FCommandLine::Get(), TEXT("-audit="), AuditDir))
		{
			AuditDir = FPaths::ConvertRelativePathToFull(AuditDir);
			if (!IFileManager::Get().DirectoryExists(*AuditDir))
			{
				UE_LOGF(LogVMTest, Error, "Audit directory not found: %ls", *AuditDir);
				return 1;
			}

			// In audit mode HLSLcc is opt-in (it is slow for large batches).
			// Default: DXC only.  Add -hlslcc to also run it.
			// Add -parallel to process scripts concurrently (disabled when -hlslcc is active).
			const bool bAuditHLSLcc  = bRunHLSLccFlag;
			const bool bAuditParallel = FParse::Param(FCommandLine::Get(), TEXT("parallel"));

			const FString NiagaraShaderUsf = FPaths::ConvertRelativePathToFull(
			    FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("FX/Niagara/Shaders/Private/NiagaraEmitterInstanceShader.usf"))
			);

			if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*NiagaraShaderUsf))
			{
				UE_LOGF(LogVMTest, Error, "NiagaraEmitterInstanceShader.usf not found: %ls", *NiagaraShaderUsf);
				return 1;
			}

			// -csv=<path>  write per-script metrics CSV.
			FString CsvPath;
			FParse::Value(FCommandLine::Get(), TEXT("-csv="), CsvPath);
			if (!CsvPath.IsEmpty())
			{
				CsvPath = FPaths::ConvertRelativePathToFull(CsvPath);
			}

			// -range=Start,Count  process only a slice of the sorted file list.
			// Used by audit_parallel.ps1 to split work across multiple processes.
			int32 RangeStart = 0;
			int32 RangeCount = 0;
			{
				FString RangeStr;
				// bShouldStopOnSeparator defaults to true which terminates on ','.
				// Pass false so "0,550" is read as a single token.
				if (FParse::Value(FCommandLine::Get(), TEXT("-range="), RangeStr, /*bShouldStopOnSeparator=*/false))
				{
					TArray<FString> Parts;
					RangeStr.ParseIntoArray(Parts, TEXT(","));
					if (Parts.Num() == 2)
					{
						RangeStart = FCString::Atoi(*Parts[0]);
						RangeCount = FCString::Atoi(*Parts[1]);
					}
					else
					{
						UE_LOGF(LogVMTest, Warning, "-range= expects Start,Count (e.g. -range=0,500) - ignoring");
					}
				}
			}

			if (bExec && !bAuditHLSLcc)
			{
				UE_LOGF(LogVMTest, Error, "-exec in audit mode compares against HLSLcc, so it needs -hlslcc as well");
				return 1;
			}
			return RunAuditMode(AuditDir, bAuditHLSLcc, NiagaraShaderUsf, EntryPoint, DumpDir, FailsDumpDir, CsvPath, RangeStart, RangeCount, bAuditParallel,
				bExec ? &ExecOptions : nullptr);
		}
	}

	// -generated=<path>: Niagara-generated HLSL injected as the emitter instance.
	// When present, -hlsl= defaults to NiagaraEmitterInstanceShader.usf.
	FString GeneratedHlslPath;
	FParse::Value(FCommandLine::Get(), TEXT("-generated="), GeneratedHlslPath);
	if (!GeneratedHlslPath.IsEmpty())
	{
		GeneratedHlslPath = FPaths::ConvertRelativePathToFull(GeneratedHlslPath);
		if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*GeneratedHlslPath))
		{
			UE_LOGF(LogVMTest, Error, "Generated file not found: %ls", *GeneratedHlslPath);
			return 1;
		}
	}

	FString HlslPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-hlsl="), HlslPath))
	{
		if (!GeneratedHlslPath.IsEmpty())
		{
			// Default source to the real NiagaraEmitterInstanceShader.usf in the plugin.
			HlslPath = FPaths::ConvertRelativePathToFull(
			    FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("FX/Niagara/Shaders/Private/NiagaraEmitterInstanceShader.usf"))
			);
		}
		else
		{
			UE_LOGF(LogVMTest, Error,
				"Usage: VectorVMCompilerTest -hlsl=<path> [-entry=<name>] [-dxc] [-hlslcc] [-bench=N]");
			UE_LOGF(LogVMTest, Error,
				"       VectorVMCompilerTest -generated=<niagara-hlsl> [-entry=<name>] [-dxc] [-hlslcc] [-bench=N]");
			UE_LOGF(LogVMTest, Error,
				"       VectorVMCompilerTest -audit=<dir> [-range=Start,Count] [-hlslcc] [-parallel] [-dump=<out>] [-dumpfails=<out>] [-csv=<out.csv>]  (NiagaraDumpBytecodeCommandlet output)");
			return 1;
		}
	}
	else
	{
		HlslPath = FPaths::ConvertRelativePathToFull(HlslPath);
	}

	if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*HlslPath))
	{
		UE_LOGF(LogVMTest, Error, "File not found: %ls", *HlslPath);
		return 1;
	}

	// Default when neither flag is given: run both and diff.
	const bool bRunDXC    = !bRunHLSLccFlag;
	const bool bRunHLSLcc = !bRunDXCFlag;

	// -bench=N  runs each compilation path N times and reports min/avg/max timing.
	// Useful for stable measurements since the first run can be slower (DLL init, etc.)
	int32 BenchIters = 1;
	FParse::Value(FCommandLine::Get(), TEXT("-bench="), BenchIters);
	BenchIters = FMath::Max(1, BenchIters);

	UE_LOGF(LogVMTest, Display, "HLSL path  : %ls", *HlslPath);
	UE_LOGF(LogVMTest, Display, "Entry point: %ls", *EntryPoint);
	UE_LOGF(LogVMTest, Display, "Paths      : %ls%ls",
		bRunDXC    ? TEXT("DXC ")    : TEXT(""),
		bRunHLSLcc ? TEXT("HLSLcc ") : TEXT(""));
	if (BenchIters > 1)
	{
		UE_LOGF(LogVMTest, Display, "Bench iters: %d", BenchIters);
	}

	// -------------------------------------------------------------------------
	// Run compiler paths
	// -------------------------------------------------------------------------

	bool bAnyFailed = false;

	FVectorVMCompilationOutput DXCOutput;
	FCompileTimingStats DXCTiming;
	if (bRunDXC)
	{
		FShaderCompilerInput Input = MakeShaderCompilerInput(HlslPath, EntryPoint, /*bForDXC=*/true, GeneratedHlslPath);
		if (!DumpDir.IsEmpty())
		{
			// Enable SPIR-V disassembly dump alongside the VVM assembly dump.
			Input.DumpDebugInfoPath = DumpDir;
		}
		TArray<double> Times;
		Times.Reserve(BenchIters);
		bool bOk = false;
		for (int32 Iter = 0; Iter < BenchIters; ++Iter)
		{
			FVectorVMCompilationOutput IterOutput;
			const double T0 = FPlatformTime::Seconds();
			bOk = TestCompileVectorVMShaderDXC(Input, IterOutput);
			Times.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			if (Iter == BenchIters - 1 || !bOk)
			{
				DXCOutput = MoveTemp(IterOutput);
			}
			if (!bOk)
			{
				break;
			}
		}
		DXCTiming = ComputeTimingStats(Times);

		if (bOk)
		{
			PrintCompilationOutput(TEXT("DXC / VVM_DXC output"), DXCOutput, DXCTiming);
			if (!DumpDir.IsEmpty() && DXCOutput.AssemblyAsString.Len() > 0)
			{
				const FString DumpPath = FPaths::Combine(DumpDir, TEXT("dxc_asm.txt"));
				FFileHelper::SaveStringToFile(DXCOutput.AssemblyAsString, *DumpPath);
				UE_LOGF(LogVMTest, Display, "Assembly dumped  : %ls", *DumpPath);
			}
		}
		else
		{
			UE_LOGF(LogVMTest, Error, "DXC compilation FAILED: %ls", *DXCOutput.Errors);
			bAnyFailed = true;
		}
	}

	FVectorVMCompilationOutput HLSLccOutput;
	FCompileTimingStats HLSLccTiming;
	if (bRunHLSLcc)
	{
		FShaderCompilerInput Input = MakeShaderCompilerInput(HlslPath, EntryPoint, /*bForDXC=*/false, GeneratedHlslPath);
		TArray<double> Times;
		Times.Reserve(BenchIters);
		bool bOk = false;
		for (int32 Iter = 0; Iter < BenchIters; ++Iter)
		{
			FVectorVMCompilationOutput IterOutput;
			const double T0 = FPlatformTime::Seconds();
			bOk = TestCompileVectorVMShader(Input, IterOutput, /*bSkipBackendOptimizations=*/false);
			Times.Add((FPlatformTime::Seconds() - T0) * 1000.0);
			if (Iter == BenchIters - 1 || !bOk)
			{
				HLSLccOutput = MoveTemp(IterOutput);
			}
			if (!bOk)
			{
				break;
			}
		}
		HLSLccTiming = ComputeTimingStats(Times);

		if (bOk)
		{
			PrintCompilationOutput(TEXT("HLSLcc / VVM_1_0 output"), HLSLccOutput, HLSLccTiming);
			if (!DumpDir.IsEmpty() && HLSLccOutput.AssemblyAsString.Len() > 0)
			{
				const FString DumpPath = FPaths::Combine(DumpDir, TEXT("hlslcc_asm.txt"));
				FFileHelper::SaveStringToFile(HLSLccOutput.AssemblyAsString, *DumpPath);
				UE_LOGF(LogVMTest, Display, "Assembly dumped  : %ls", *DumpPath);
			}
		}
		else
		{
			UE_LOGF(LogVMTest, Error, "HLSLcc compilation FAILED: %ls", *HLSLccOutput.Errors);
			bAnyFailed = true;
		}
	}

	// -------------------------------------------------------------------------
	// Side-by-side diff (only when both paths ran successfully)
	// -------------------------------------------------------------------------

	if (bRunDXC && bRunHLSLcc && !bAnyFailed)
	{
		PrintDiff(HLSLccOutput, DXCOutput, HLSLccTiming, DXCTiming);
		PrintSemanticDiff(HLSLccOutput, DXCOutput);
		// PrintChannelSlice(HLSLccOutput, DXCOutput, /*Dataset=*/0, /*Channel=*/132, /*Occurrence=*/0,
		//	TEXT("e:/temp/ch132_slice.txt"), TEXT("OutputDataInt"));
		// PrintChannelSlice(HLSLccOutput, DXCOutput, /*Dataset=*/0, /*Channel=*/24, /*Occurrence=*/0,
		//	TEXT("e:/temp/ch24_slice.txt"), TEXT("OutputDataFloat"));
		// PrintChannelSlice(HLSLccOutput, DXCOutput, /*Dataset=*/0, /*Channel=*/25, /*Occurrence=*/0,
		//	TEXT("e:/temp/ch25_slice.txt"), TEXT("OutputDataFloat"));
	}

	// -------------------------------------------------------------------------
	// Execution on the VM (-exec)
	// -------------------------------------------------------------------------

	if (bExec && !bAnyFailed)
	{
		uint32 CbufferBytes = 0;
		FString LayoutError;
		FString PreprocessedSource;
		const FShaderCompilerInput LayoutInput = MakeShaderCompilerInput(HlslPath, EntryPoint, /*bForDXC=*/true, GeneratedHlslPath);
		if (!TestGetVectorVMCbufferByteSize(LayoutInput, CbufferBytes, LayoutError, &PreprocessedSource))
		{
			UE_LOGF(LogVMTest, Error, "Exec: cannot determine the cbuffer layout: %ls", *LayoutError);
			return 1;
		}
		const FVMExecDataTypes Types = ParseVMExecDataTypes(PreprocessedSource, CbufferBytes);
		const FString OverrideError = ValidateVMExecParameterOverrides(Types, ExecOptions);
		if (!OverrideError.IsEmpty())
		{
			UE_LOGF(LogVMTest, Error, "Exec: %ls", *OverrideError);
			return 1;
		}

		PrintSeparator(TEXT("Execution"));
		TArray<FVMExecResult> ExecResults;
		if (bRunDXC && bRunHLSLcc)
		{
			ExecResults.Add(ExecCompareVectorVM(HLSLccOutput, TEXT("HLSLcc"), DXCOutput, TEXT("DXC"), CbufferBytes, Types, ExecOptions));
		}
		if (!(bRunDXC && bRunHLSLcc) || FParse::Value(FCommandLine::Get(), TEXT("-execprint="), ExecOptions.NumPrintedInstances))
		{
			if (bRunDXC)
			{
				ExecResults.Add(ExecPrintVectorVM(DXCOutput, TEXT("DXC"), CbufferBytes, Types, ExecOptions));
			}
			if (bRunHLSLcc)
			{
				ExecResults.Add(ExecPrintVectorVM(HLSLccOutput, TEXT("HLSLcc"), CbufferBytes, Types, ExecOptions));
			}
		}

		bool bExecFailed = false;
		for (const FVMExecResult& Exec : ExecResults)
		{
			if (!Exec.bExecuted)
			{
				UE_LOGF(LogVMTest, Error, "Exec failed: %ls", *Exec.Error);
				bExecFailed = true;
				continue;
			}
			TArray<FString> Lines;
			Exec.Report.ParseIntoArrayLines(Lines);
			for (const FString& Line : Lines)
			{
				UE_LOGF(LogVMTest, Display, "%ls", *Line);
			}
			bExecFailed |= Exec.NumMismatched > 0;
		}
		UE_LOGF(LogVMTest, Display, "Exec result: %ls", bExecFailed ? TEXT("FAIL") : TEXT("PASS"));
		bAnyFailed |= bExecFailed;
	}

	return bAnyFailed ? 1 : 0;
}
