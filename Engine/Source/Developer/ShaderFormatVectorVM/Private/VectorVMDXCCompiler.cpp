// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMDXCCompiler.h"
#include "VectorVMBytecodeValidator.h"
#include "VectorVMCbufferLayout.h"
#include "VectorVMSpirvTranslator.h"
#include "VectorVMTestCompile.h"

#include "HAL/IConsoleManager.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"

#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderConductorContext.h"
#include "ShaderFormatVectorVM.h"
#include "ShaderPreprocessor.h"
#include "ShaderPreprocessTypes.h"
#include "VectorVM.h"

DEFINE_LOG_CATEGORY_STATIC(LogVectorVMDXCCompiler, Log, All);

// -----------------------------------------------------------------------------
// Console variables
// -----------------------------------------------------------------------------

static TAutoConsoleVariable<int32> CVarVectorVMCompilerValidateDXC(
    TEXT("r.VectorVM.Compiler.ValidateDXC"),
    0,
    TEXT("When using the VVM_DXC (DXC/SPIR-V) compilation path, also run the\n") TEXT("HLSLcc (VVM_1_0) path and compare the resulting bytecode.\n")
        TEXT("0: Disabled (default)\n") TEXT("1: Enabled - logs a detailed diff report on any mismatch"),
    ECVF_Default
);

static TAutoConsoleVariable<int32> CVarVectorVMCompilerDXCOptLevel(
    TEXT("r.VectorVM.Compiler.DXCOptLevel"),
    0,
    TEXT("Optional SPIR-V optimization level for the VVM_DXC path, on top of the required pass list that always runs.\n")
        TEXT("0: Required passes only (default)\n") TEXT("1+: Reserved for future optional passes; currently the same as 0"),
    ECVF_Default
);

static TAutoConsoleVariable<bool> CVarVectorVMCompilerDXCFailOnSpirvPassError(
    TEXT("r.VectorVM.Compiler.DXCFailOnSpirvPassError"),
    false,
    TEXT("When a required SPIR-V pass (inlining, loop unrolling, SSA rewrite, ...) fails on the VVM_DXC path:\n")
        TEXT("false: log a warning and continue; the translator rejects most constructs a failed pass leaves behind (default)\n")
        TEXT("true: fail the compile.\n")
        TEXT("This is read where the compile runs, so set it in an ini to affect ShaderCompileWorker."),
    ECVF_Default
);

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

/** Build the FShaderConductorOptions suited for VectorVM SPIR-V output. */
static CrossCompiler::FShaderConductorOptions MakeVectorVMConductorOptions()
{
	CrossCompiler::FShaderConductorOptions Options;

	// DXC runs with -fcgl (see CompileVectorVMShaderDXCInternal): it emits SPIR-V without legalization or optimization,
	// and OptimizeSpirvForVectorVM runs both. Do NOT use -Od instead: with -Od, DXC uses a by-reference calling
	// convention (OpVariable + pointer arguments) for every function call, which prevents the spirv-tools --ssa-rewrite
	// pass from promoting those variables to SSA values.

	// Match HLSLcc's row-major matrix convention.
	Options.bPackMatricesInRowMajor = true;

	// Conservative SM6.0 - no SM6.2+ features needed for scalar CPU execution.
	Options.ShaderModel = { 6, 0 };

	// Match the HLSL version used by the existing HLSLcc path.
	Options.HlslVersion = 2018;

	// Enable DXC's FMA pass: it promotes eligible mul+add pairs to OpExtInst GLSLstd450 Fma, which the SPIR-V
	// translator maps directly to EVectorVMOp::mad - a 3-input VVM opcode that matches HLSLcc's output.
	Options.bEnableFMAPass = true;

	return Options;
}

/**
 * Scan the SPIR-V binary and set the Unroll loop-control bit (bit 0) on every OpLoopMerge instruction that does not
 * already request DontUnroll.
 *
 * spirv-tools '--loop-unroll' only unrolls loops that carry the Unroll hint. DXC never emits this hint for ordinary
 * for-loops, even when the trip count is a compile-time constant. Setting the hint here allows the subsequent
 * '--loop-unroll' pass to handle constant-bound loops, which is required because VVM has no loop instructions - all
 * control flow must be straight-line code.
 *
 * Loops with a non-constant trip count are left alone by '--loop-unroll' (the pass skips them gracefully), and loops
 * with DontUnroll are untouched.
 */
static void SetLoopUnrollHints(TArray<uint32>& Spirv)
{
	constexpr uint32 SpvOpLoopMerge = 246u;
	constexpr uint32 LoopControl_Unroll = 1u;
	constexpr uint32 LoopControl_DontUnroll = 2u;

	const int32 N = Spirv.Num();
	int32 Idx = 5; // skip the 5-word SPIR-V module header
	while (Idx < N)
	{
		const uint32 Word0 = Spirv[Idx];
		const uint32 WordCount = Word0 >> 16;
		const uint32 Opcode = Word0 & 0xFFFFu;

		if (WordCount == 0)
		{
			break; // malformed - avoid infinite loop
		}

		// OpLoopMerge layout: [WordCount|Opcode, MergeBlock, ContinueTarget, LoopControl, ...] LoopControl is always at
		// offset 3 from the instruction start.
		if (Opcode == SpvOpLoopMerge && WordCount >= 4)
		{
			uint32& LoopControl = Spirv[Idx + 3];
			if (!(LoopControl & LoopControl_DontUnroll))
			{
				LoopControl |= LoopControl_Unroll;
			}
		}

		Idx += static_cast<int32>(WordCount);
	}
}

namespace UE::VectorVM::DXC::Private
{
	constexpr uint32 SpvOpNameCode = 5u;
	constexpr uint32 SpvOpFunctionCode = 54u;
	constexpr uint32 SpvOpFDivCode = 136u;
	constexpr uint32 SpvOpDecorateCode = 71u;
	constexpr uint32 SpvDecorationNoContraction = 42u;
	constexpr uint32 SpvFunctionControlDontInline = 2u;

	/** True for the opcodes that may precede the first type declaration (capabilities, debug names, annotations). */
	static bool IsPreambleOpcode(uint32 Opcode)
	{
		switch (Opcode)
		{
		case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 10: case 11: case 14: case 15: case 16: case 17:
		case 71: case 72: case 73: case 74: case 75: case 317: case 330: case 331: case 332: case 5632: case 5633:
			return true;
		default:
			return false;
		}
	}

	/** Reads the literal string operand in words [Start, End) (nul-terminated, packed four characters per word). */
	static FString ReadSpirvString(const TArray<uint32>& Spirv, int32 Start, int32 End)
	{
		FString Result;
		for (int32 WordIdx = Start; WordIdx < End; ++WordIdx)
		{
			const uint32 Word = Spirv[WordIdx];
			for (int32 Byte = 0; Byte < 4; ++Byte)
			{
				const ANSICHAR Char = static_cast<ANSICHAR>((Word >> (8 * Byte)) & 0xFFu);
				if (Char == 0)
				{
					return Result;
				}
				Result.AppendChar(static_cast<TCHAR>(Char));
			}
		}
		return Result;
	}

	static bool IsIdentChar(ANSICHAR Char)
	{
		return FCharAnsi::IsAlnum(Char) || Char == '_';
	}
}

/**
 * Decorates every OpFDiv result with NoContraction, so that divisions stay exact divisions (see the folding policy in
 * VectorVMIRPasses.cpp). spirv-opt does not apply its floating-point folding rules to NoContraction instructions, so it
 * cannot rewrite x / c into x * (1 / c), and cannot fold a division whose divisor only becomes zero after other folds
 * (1 / (a - a)); both would also differ from the VM's guarded divide, which returns 0 when |divisor| <= 1e-8. The
 * translator's own folds evaluate divisions with the VM's guard (VectorVMConstantFold.h).
 */
static void MarkDivisionsNoContraction(TArray<uint32>& Spirv)
{
	using namespace UE::VectorVM::DXC::Private;

	TArray<uint32> DivisionIds;
	int32 InsertAt = INDEX_NONE;
	int32 Idx = 5; // skip the 5-word SPIR-V module header
	while (Idx < Spirv.Num())
	{
		const uint32 WordCount = Spirv[Idx] >> 16;
		const uint32 Opcode = Spirv[Idx] & 0xFFFFu;
		if (WordCount == 0 || Idx + static_cast<int32>(WordCount) > Spirv.Num())
		{
			return; // malformed - leave the module alone
		}
		if (InsertAt == INDEX_NONE && !IsPreambleOpcode(Opcode))
		{
			InsertAt = Idx;
		}
		if (Opcode == SpvOpFDivCode && WordCount >= 3)
		{
			DivisionIds.Add(Spirv[Idx + 2]);
		}
		Idx += static_cast<int32>(WordCount);
	}
	if (DivisionIds.IsEmpty() || InsertAt == INDEX_NONE)
	{
		return;
	}

	TArray<uint32> Decorations;
	Decorations.Reserve(DivisionIds.Num() * 3);
	for (const uint32 Id : DivisionIds)
	{
		Decorations.Add((3u << 16) | SpvOpDecorateCode);
		Decorations.Add(Id);
		Decorations.Add(SpvDecorationNoContraction);
	}
	Spirv.Insert(Decorations, InsertAt);
}

/**
 * Collects the names of functions declared [noinline] in the preprocessed source, split by whether the declaration came
 * from VVM_EXTERN_BEGIN, which adds the [VVMExtern] marker after [noinline] (see VectorVM.ush).
 */
static void CollectNoInlineFunctions(FAnsiStringView Source, TSet<FString>& OutHelpers, TSet<FString>& OutExterns)
{
	using namespace UE::VectorVM::DXC::Private;

	const int32 Len = Source.Len();
	auto SkipSpace = [&Source, Len](int32 Pos)
	{
		while (Pos < Len && FCharAnsi::IsWhitespace(Source[Pos]))
		{
			++Pos;
		}
		return Pos;
	};
	auto ReadIdent = [&Source, Len](int32& Pos)
	{
		const int32 Start = Pos;
		while (Pos < Len && IsIdentChar(Source[Pos]))
		{
			++Pos;
		}
		return FString(Source.Mid(Start, Pos - Start));
	};

	const FAnsiStringView Keyword("noinline");
	for (int32 Pos = 0; Pos + Keyword.Len() <= Len; ++Pos)
	{
		if (Source[Pos] != 'n' || Source.Mid(Pos, Keyword.Len()) != Keyword)
		{
			continue;
		}
		// Must be the attribute [noinline], possibly with spaces inside the brackets.
		int32 Before = Pos - 1;
		while (Before >= 0 && FCharAnsi::IsWhitespace(Source[Before]))
		{
			--Before;
		}
		int32 Cursor = SkipSpace(Pos + Keyword.Len());
		if (Before < 0 || Source[Before] != '[' || Cursor >= Len || Source[Cursor] != ']')
		{
			continue;
		}

		// Further attributes, then the declaration up to the parameter list; the name is the last identifier before '('.
		bool bExtern = false;
		Cursor = SkipSpace(Cursor + 1);
		while (Cursor < Len && Source[Cursor] == '[')
		{
			Cursor = SkipSpace(Cursor + 1);
			bExtern |= ReadIdent(Cursor) == TEXT("VVMExtern");
			while (Cursor < Len && Source[Cursor] != ']')
			{
				++Cursor;
			}
			Cursor = SkipSpace(Cursor + 1);
		}
		FString Name;
		while (Cursor < Len && Source[Cursor] != '(' && Source[Cursor] != ';' && Source[Cursor] != '{')
		{
			if (FCharAnsi::IsAlpha(Source[Cursor]) || Source[Cursor] == '_')
			{
				Name = ReadIdent(Cursor);
			}
			else
			{
				++Cursor;
			}
		}
		if (!Name.IsEmpty() && Cursor < Len && Source[Cursor] == '(')
		{
			(bExtern ? OutExterns : OutHelpers).Add(Name);
		}
		Pos = Cursor;
	}
}

/**
 * Clears DontInline on functions that the source marks [noinline] but that are not VM operations or external functions
 * (VVM_EXTERN_BEGIN). VectorVM has no calls, so such a helper is inlined like any other; left alone, its call would be
 * compiled as an external function call that nothing binds. SPIR-V names overloads alike, so a [noinline] helper that
 * shares its name with a VM operation or external function cannot be told apart from it: that is a compile error.
 */
static bool AllowInliningNoInlineHelpers(TArray<uint32>& Spirv, const FShaderPreprocessOutput& PreprocessOutput, FString& OutErrors)
{
	using namespace UE::VectorVM::DXC::Private;

	TSet<FString> Helpers;
	TSet<FString> Externs;
	CollectNoInlineFunctions(PreprocessOutput.GetSourceViewAnsi(), Helpers, Externs);
	if (Helpers.IsEmpty())
	{
		return true;
	}
	for (const FString& Helper : Helpers)
	{
		if (Externs.Contains(Helper))
		{
			OutErrors = FString::Printf(
				TEXT("VVM_DXC: the [noinline] function '%s' has the same name as a VM operation or external function, so it cannot be inlined. Rename it or remove [noinline]."),
				*Helper);
			return false;
		}
	}

	TMap<uint32, FString> Names;
	int32 Idx = 5; // skip the 5-word SPIR-V module header
	while (Idx < Spirv.Num())
	{
		const uint32 WordCount = Spirv[Idx] >> 16;
		const uint32 Opcode = Spirv[Idx] & 0xFFFFu;
		if (WordCount == 0 || Idx + static_cast<int32>(WordCount) > Spirv.Num())
		{
			return true; // malformed - leave the module alone
		}
		if (Opcode == SpvOpNameCode && WordCount >= 3)
		{
			Names.Add(Spirv[Idx + 1], ReadSpirvString(Spirv, Idx + 2, Idx + static_cast<int32>(WordCount)));
		}
		else if (Opcode == SpvOpFunctionCode && WordCount >= 5)
		{
			const FString* Name = Names.Find(Spirv[Idx + 2]);
			if (Name != nullptr && Helpers.Contains(*Name))
			{
				Spirv[Idx + 3] &= ~SpvFunctionControlDontInline;
			}
		}
		Idx += static_cast<int32>(WordCount);
	}
	return true;
}

/** Joins every pending ShaderConductor error; DXC can fail without any error text, so that case still yields a message. */
static FString FlushConductorErrors(CrossCompiler::FShaderConductorContext& Context, const TCHAR* Stage)
{
	TArray<FShaderCompilerError> Errors;
	Context.FlushErrors(Errors);

	FString Result;
	for (const FShaderCompilerError& Error : Errors)
	{
		if (!Result.IsEmpty())
		{
			Result += TEXT("\n");
		}
		Result += Error.GetErrorString();
	}
	if (Result.IsEmpty())
	{
		Result = FString::Printf(TEXT("VVM_DXC: DXC failed %s without reporting an error"), Stage);
	}
	return Result;
}

/**
 * SPIR-V passes run via spirv-tools after DXC compilation.
 * Returns false (with OutErrors set) only when a required pass fails and r.VectorVM.Compiler.DXCFailOnSpirvPassError is
 * set.
 */
static bool OptimizeSpirvForVectorVM(CrossCompiler::FShaderConductorContext& Context, TArray<uint32>& InOutSpirv, FString& OutErrors)
{
	// These passes are split into two tiers:
	//
	// Required (always run) - the translator depends on these for correctness:
	//
	//   Pass 0 - What DXC runs by default; it runs with -fcgl so that divisions can be marked first:
	//   --legalize-hlsl                   HLSL legalization.
	//   -O                                the spirv-tools performance recipe.
	//
	//   Pass 1 - Inline function calls so loop unrolling works everywhere:
	//   --inline-entry-points-exhaustive  inline all non-entry function calls.
	//   --merge-blocks                    merge trivially-mergeable basic blocks.
	//
	//   Pass 2 - Unroll constant-bound loops (VVM has no loop instructions):
	//   SetLoopUnrollHints()  set Unroll bit on all OpLoopMerge instructions.
	//   --loop-unroll         spirv-tools pass that processes loops with Unroll hint.
	//   --merge-blocks        re-merge after unrolling.
	//
	//   Note: DXC -Gfa already flattens if/else to OpSelect before SPIR-V is
	//   emitted, so a separate selection-flattening pass is not needed here.
	//   (--flatten-selection-construct does not exist in the bundled SPIRV-Tools.)
	//
	//   Pass 3 - Scalarize variables:
	//   --ssa-rewrite                   promote Function-storage-class variables to SSA.
	//   --scalar-replacement=100        decompose composite (vector/struct) variables.
	//   --ssa-rewrite                   promote the scalar variables that scalar replacement split off; the
	//                                   translator applies stores in program order, so a store left in a branch
	//                                   would otherwise take effect unconditionally.
	//
	//   Pass 4 - Simplify and clean up:
	//   --simplify-instructions         constant-fold; folds Construct+ExtInst patterns.
	//   --eliminate-dead-code-aggressive  remove ops whose results are never consumed.
	//   --redundancy-elimination        common-subexpression elimination (always on).
	//
	// Optional (DXCOptLevel > 0) - additional quality improvements:
	//   (reserved for future passes)

	// Mark all loops as candidates for unrolling before the pass pipeline runs. This must be done before
	// --inline-entry-points-exhaustive so the hint survives through the inlining and block-merging passes that precede
	// --loop-unroll.
	SetLoopUnrollHints(InOutSpirv);

	// Run each required pass individually so we know exactly which one fails.
	static const ANSICHAR* RequiredPasses[] =
	{
		// What DXC runs by default after code generation, skipped by -fcgl: HLSL legalization, then the performance
		// recipe. Divisions are already marked NoContraction, so neither folds them.
		"--legalize-hlsl",
		"-O",
		"--inline-entry-points-exhaustive",
		"--merge-blocks",
		// --loop-unroll only processes loops with the Unroll loop-control bit. SetLoopUnrollHints() patches every
		// OpLoopMerge to carry that bit so that all constant-bound loops are unrolled here. Non-constant loops are
		// skipped gracefully by spirv-tools.
		"--loop-unroll",
		"--merge-blocks",
		"--ssa-rewrite",
		"--scalar-replacement=100",
		"--ssa-rewrite",
		"--simplify-instructions",
		"--eliminate-dead-code-aggressive",
		"--redundancy-elimination",
	};

	const bool bFailOnPassError = CVarVectorVMCompilerDXCFailOnSpirvPassError.GetValueOnAnyThread();
	for (int32 i = 0; i < (int32)UE_ARRAY_COUNT(RequiredPasses); ++i)
	{
		if (!Context.OptimizeSpirv(InOutSpirv, &RequiredPasses[i], 1))
		{
			if (bFailOnPassError)
			{
				OutErrors = FString::Printf(TEXT("VVM_DXC: required SPIR-V pass '%hs' failed"), RequiredPasses[i]);
				return false;
			}
			UE_LOGF(LogVectorVMDXCCompiler, Warning,
				"SPIR-V required pass '%ls' failed - continuing", ANSI_TO_TCHAR(RequiredPasses[i]));
		}
	}

	if (CVarVectorVMCompilerDXCOptLevel.GetValueOnAnyThread() > 0)
	{
		// Reserved for future optional passes.
	}
	return true;
}

/** Dump SPIR-V disassembly to the shader debug info folder (when enabled via Input.DumpDebugInfoPath). */
static void DumpSpirvDisassembly(const FShaderCompilerInput& Input, const TArray<uint32>& Spirv)
{
	if (!Input.DumpDebugInfoEnabled())
	{
		return;
	}

	TArray<ANSICHAR> Disassembly;
	if (CrossCompiler::FShaderConductorContext::Disassemble(
	        CrossCompiler::EShaderConductorIR::Spirv, Spirv.GetData(), Spirv.Num() * sizeof(uint32), Disassembly
	    ))
	{
		const FString OutPath = FPaths::Combine(Input.DumpDebugInfoPath, TEXT("dxc_spirv.disasm"));
		FFileHelper::SaveStringToFile(ANSI_TO_TCHAR(Disassembly.GetData()), *OutPath);
	}
}

// ExtractCbufferDeclaredLayoutFromHlsl is implemented in VectorVMCbufferLayout.cpp.

// -----------------------------------------------------------------------------
// Internal compilation core (HLSL -> SPIR-V -> VVM bytecode)
// -----------------------------------------------------------------------------

/**
 * Runs the full DXC/SPIR-V pipeline for a preprocessed source and returns the raw FVectorVMCompilationOutput. Does NOT
 * validate against HLSLcc or serialise to FShaderCompilerOutput - callers handle that.
 */
static bool CompileVectorVMShaderDXCInternal(
    const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FVectorVMCompilationOutput& OutVMOutput
)
{
	using namespace CrossCompiler;

	// -Gfa: avoid flow control - DXC will lower if/else to OpSelect where possible, which is what VectorVM requires (no
	// branching).
	TArray<FString> ExtraDxcArgs;
	ExtraDxcArgs.Add(TEXT("-Gfa"));
	// -fcgl: emit SPIR-V without DXC's legalization and optimization passes; OptimizeSpirvForVectorVM runs them after
	// marking every division NoContraction (MarkDivisionsNoContraction). DXC's passes would otherwise fold first: they
	// rewrite x / c into x * (1 / c) and fold c1 / c2 and 1 / (a - a) with IEEE division, which differ from the VM's
	// divide when |c| <= 1e-8 (the VM returns 0).
	ExtraDxcArgs.Add(TEXT("-fcgl"));

	// -------------------------------------------------------------------------
	// Step 1: HLSL -> SPIR-V via ShaderConductor/DXC
	// -------------------------------------------------------------------------

	FShaderConductorContext Context;

	// VectorVM HLSL has no GPU stage semantics; SF_Vertex is used here to match the HLSLcc path (HSF_VertexShader) and
	// avoid compute-shader specific validation requirements (e.g. [numthreads]).
	if (!Context.LoadSource(PreprocessOutput.GetSourceViewAnsi(), Input.VirtualSourceFilePath, Input.EntryPointName, SF_Vertex, nullptr, &ExtraDxcArgs))
	{
		OutVMOutput.Errors = FlushConductorErrors(Context, TEXT("loading the HLSL source"));
		return false;
	}

	TArray<uint32> SpirvBinary;
	if (!Context.CompileHlslToSpirv(MakeVectorVMConductorOptions(), SpirvBinary))
	{
		OutVMOutput.Errors = FlushConductorErrors(Context, TEXT("compiling HLSL to SPIR-V"));
		return false;
	}

	// -------------------------------------------------------------------------
	// Step 2: SPIR-V passes (required for correctness + optional quality)
	// -------------------------------------------------------------------------

	if (!AllowInliningNoInlineHelpers(SpirvBinary, PreprocessOutput, OutVMOutput.Errors))
	{
		return false;
	}
	MarkDivisionsNoContraction(SpirvBinary);
	if (!OptimizeSpirvForVectorVM(Context, SpirvBinary, OutVMOutput.Errors))
	{
		return false;
	}

	// -------------------------------------------------------------------------
	// Debug output
	// -------------------------------------------------------------------------

	DumpSpirvDisassembly(Input, SpirvBinary);

	// -------------------------------------------------------------------------
	// Step 3: SPIR-V -> VectorVM bytecode
	// -------------------------------------------------------------------------

	// Build the declared-cbuffer-size map from the preprocessed HLSL so that the translator uses the full struct sizes
	// (matching HLSLcc's layout) rather than the high-water mark of only the accessed SPIR-V members.
	TMap<FString, uint32> MemberCStructOffsets;
	FString CbufferLayoutError;
	const TArray<TPair<FString, uint32>> CbufferLayout = ExtractCbufferDeclaredLayoutFromHlsl(PreprocessOutput, MemberCStructOffsets, CbufferLayoutError);
	if (!CbufferLayoutError.IsEmpty())
	{
		OutVMOutput.Errors = CbufferLayoutError;
		return false;
	}

	return TranslateSpirvToVectorVM(MakeArrayView(SpirvBinary.GetData(), SpirvBinary.Num()), Input, OutVMOutput, &CbufferLayout, &MemberCStructOffsets);
}

// -----------------------------------------------------------------------------
// Public entry point (shader compiler pipeline)
// -----------------------------------------------------------------------------

bool CompileVectorVMShaderDXC(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output)
{
	FVectorVMCompilationOutput VMOutput;
	const bool bResult = CompileVectorVMShaderDXCInternal(Input, PreprocessOutput, VMOutput);

	if (bResult)
	{
		// Optional: cross-validate against HLSLcc reference output.
		if (CVarVectorVMCompilerValidateDXC.GetValueOnAnyThread() != 0)
		{
			ValidateVectorVMBytecode(Input, PreprocessOutput, VMOutput);
		}

		FMemoryWriter Ar(Output.ShaderCode.GetWriteAccess(), true);
		Ar << VMOutput;
		Output.bSucceeded = true;
	}
	else
	{
		Output.Errors.Add(FShaderCompilerError(VMOutput.Errors.IsEmpty() ? TEXT("VVM_DXC: compilation failed without an error message") : *VMOutput.Errors));
	}

	return bResult;
}

// -----------------------------------------------------------------------------
// Test entry point (used by VectorVMCompilerTest standalone program)
// -----------------------------------------------------------------------------

bool TestCompileVectorVMShaderDXC(const FShaderCompilerInput& Input, FVectorVMCompilationOutput& OutVMOutput)
{
	FShaderPreprocessOutput PreprocessOutput;
	if (!UE::ShaderCompilerCommon::ExecuteShaderPreprocessingSteps(PreprocessOutput, Input, Input.Environment))
	{
		if (PreprocessOutput.GetErrors().Num() > 0)
		{
			FString ErrorStr;
			for (const FShaderCompilerError& Err : PreprocessOutput.GetErrors())
			{
				ErrorStr += Err.GetErrorString() + TEXT("\r\n");
			}
			OutVMOutput.Errors = MoveTemp(ErrorStr);
		}
		return false;
	}

	return CompileVectorVMShaderDXCInternal(Input, PreprocessOutput, OutVMOutput);
}

bool TestGetVectorVMCbufferByteSize(const FShaderCompilerInput& Input, uint32& OutBytes, FString& OutError, FString* OutPreprocessedSource)
{
	OutBytes = 0;
	FShaderPreprocessOutput PreprocessOutput;
	if (!UE::ShaderCompilerCommon::ExecuteShaderPreprocessingSteps(PreprocessOutput, Input, Input.Environment))
	{
		OutError = TEXT("preprocessing failed");
		return false;
	}

	TMap<FString, uint32> MemberCStructOffsets;
	const TArray<TPair<FString, uint32>> CbufferLayout = ExtractCbufferDeclaredLayoutFromHlsl(PreprocessOutput, MemberCStructOffsets, OutError);
	if (!OutError.IsEmpty())
	{
		return false;
	}
	for (const TPair<FString, uint32>& Cbuffer : CbufferLayout)
	{
		OutBytes += Cbuffer.Value;
	}
	if (OutPreprocessedSource != nullptr)
	{
		const FAnsiStringView Source = PreprocessOutput.GetSourceViewAnsi();
		*OutPreprocessedSource = FString(Source);
	}
	return true;
}
