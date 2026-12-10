// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VectorVMBytecodeValidator.h"

#include "Misc/StringBuilder.h"
#include "ShaderCompilerCommon.h"
#include "ShaderCompilerCore.h"
#include "ShaderFormatVectorVM.h"
#include "ShaderPreprocessTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogVectorVMValidator, Log, All);

// ---------------------------------------------------------------------------
// Forward declaration of the internal HLSLcc compilation entry point. Defined in VectorVMShaderCompiler.cpp (same
// module, no public header needed).
// ---------------------------------------------------------------------------
bool CompileVectorVMShader(
    const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FVectorVMCompilationOutput& OutCompilationOutput, bool bSkipBackendOptimizations
);

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/** Append a section header to the report string builder. */
static void AppendSection(TStringBuilder<4096>& SB, const TCHAR* Title)
{
	SB.Append(TEXT("\n--- "));
	SB.Append(Title);
	SB.Append(TEXT(" ---\n"));
}

/** Compare two byte arrays, returning a human-readable diff summary. */
static void CompareBytecode(TStringBuilder<4096>& SB, const TArray<uint8>& HLSLccBytes, const TArray<uint8>& DXCBytes)
{
	AppendSection(SB, TEXT("ByteCode"));

	SB.Appendf(TEXT("  HLSLcc  size: %d bytes\n"), HLSLccBytes.Num());
	SB.Appendf(TEXT("  DXC     size: %d bytes\n"), DXCBytes.Num());

	if (HLSLccBytes == DXCBytes)
	{
		SB.Append(TEXT("  [MATCH] Bytecode is byte-identical.\n"));
		return;
	}

	SB.Append(TEXT("  [MISMATCH] Bytecode differs.\n"));

	// Dump both as hex with mismatches highlighted, first 128 bytes max.
	const int32 DumpLen = FMath::Min3(HLSLccBytes.Num(), DXCBytes.Num(), 128);
	int32 DiffCount = 0;
	for (int32 i = 0; i < DumpLen; ++i)
	{
		if (HLSLccBytes[i] != DXCBytes[i])
		{
			SB.Appendf(TEXT("  [%03d]  HLSLcc=0x%02X  DXC=0x%02X  <-- DIFF\n"), i, HLSLccBytes[i], DXCBytes[i]);
			++DiffCount;
			if (DiffCount >= 32)
			{
				SB.Append(TEXT("  ... (more differences truncated)\n"));
				break;
			}
		}
	}

	if (HLSLccBytes.Num() != DXCBytes.Num())
	{
		const int32 Extra = FMath::Abs(HLSLccBytes.Num() - DXCBytes.Num());
		SB.Appendf(TEXT("  Trailing %d extra byte(s) in the %s output.\n"), Extra, HLSLccBytes.Num() > DXCBytes.Num() ? TEXT("HLSLcc") : TEXT("DXC"));
	}
}

/** Compare NumOps and MaxTempRegistersUsed. */
static bool CompareStats(TStringBuilder<4096>& SB, const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC)
{
	AppendSection(SB, TEXT("Operation / Register Counts"));

	const bool bNumOpsMatch = (HLSLcc.NumOps == DXC.NumOps);
	const bool bRegsMatch = (HLSLcc.MaxTempRegistersUsed == DXC.MaxTempRegistersUsed);

	SB.Appendf(TEXT("  NumOps              HLSLcc=%-5u  DXC=%-5u  %s\n"), HLSLcc.NumOps, DXC.NumOps, bNumOpsMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]"));

	SB.Appendf(
	    TEXT("  MaxTempRegisters    HLSLcc=%-5d  DXC=%-5d  %s\n"),
	    HLSLcc.MaxTempRegistersUsed,
	    DXC.MaxTempRegistersUsed,
	    bRegsMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]")
	);

	return bNumOpsMatch && bRegsMatch;
}

/** Compare constant tables. */
static bool CompareConstants(TStringBuilder<4096>& SB, const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC)
{
	AppendSection(SB, TEXT("Internal Constants"));

	const bool bCountMatch = (HLSLcc.InternalConstantOffsets.Num() == DXC.InternalConstantOffsets.Num());
	const bool bDataMatch = (HLSLcc.InternalConstantData == DXC.InternalConstantData);
	const bool bTypeMatch = (HLSLcc.InternalConstantTypes == DXC.InternalConstantTypes);

	SB.Appendf(
	    TEXT("  ConstantCount  HLSLcc=%-4d  DXC=%-4d  %s\n"),
	    HLSLcc.InternalConstantOffsets.Num(),
	    DXC.InternalConstantOffsets.Num(),
	    bCountMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]")
	);

	SB.Appendf(TEXT("  ConstantData   %s\n"), bDataMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]"));
	SB.Appendf(TEXT("  ConstantTypes  %s\n"), bTypeMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]"));

	if (!bDataMatch && bCountMatch)
	{
		// Show per-constant comparison (up to 16).
		const int32 NumConsts = FMath::Min(HLSLcc.InternalConstantOffsets.Num(), 16);
		for (int32 i = 0; i < NumConsts; ++i)
		{
			const int32 OffH = HLSLcc.InternalConstantOffsets[i];
			const int32 OffD = DXC.InternalConstantOffsets[i];

			// Constants are 4 bytes each in InternalConstantData.
			uint32 ValH = 0, ValD = 0;
			if (OffH + 4 <= HLSLcc.InternalConstantData.Num())
			{
				FMemory::Memcpy(&ValH, HLSLcc.InternalConstantData.GetData() + OffH, 4);
			}
			if (OffD + 4 <= DXC.InternalConstantData.Num())
			{
				FMemory::Memcpy(&ValD, DXC.InternalConstantData.GetData() + OffD, 4);
			}

			const bool bValMatch = (ValH == ValD);
			SB.Appendf(TEXT("    [%02d] HLSLcc=0x%08X  DXC=0x%08X  %s\n"), i, ValH, ValD, bValMatch ? TEXT("[ok]") : TEXT("[DIFF]"));
		}
		if (HLSLcc.InternalConstantOffsets.Num() > 16)
		{
			SB.Append(TEXT("    ... (more constants truncated)\n"));
		}
	}

	return bCountMatch && bDataMatch && bTypeMatch;
}

/** Compare external function tables. */
static bool CompareExternalFunctions(TStringBuilder<4096>& SB, const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC)
{
	AppendSection(SB, TEXT("External Function Table (CalledVMFunctionTable)"));

	const bool bCountMatch = (HLSLcc.CalledVMFunctionTable.Num() == DXC.CalledVMFunctionTable.Num());
	SB.Appendf(
	    TEXT("  FunctionCount  HLSLcc=%-4d  DXC=%-4d  %s\n"),
	    HLSLcc.CalledVMFunctionTable.Num(),
	    DXC.CalledVMFunctionTable.Num(),
	    bCountMatch ? TEXT("[MATCH]") : TEXT("[MISMATCH]")
	);

	const int32 NumFuncs = FMath::Min(HLSLcc.CalledVMFunctionTable.Num(), DXC.CalledVMFunctionTable.Num());
	bool bAllMatch = bCountMatch;
	for (int32 i = 0; i < NumFuncs; ++i)
	{
		const FCalledVMFunction& FH = HLSLcc.CalledVMFunctionTable[i];
		const FCalledVMFunction& FD = DXC.CalledVMFunctionTable[i];

		const bool bNameMatch = (FH.Name == FD.Name);
		const bool bInputsMatch = (FH.InputParamLocations == FD.InputParamLocations);
		const bool bOutputsMatch = (FH.NumOutputs == FD.NumOutputs);
		const bool bEntryMatch = bNameMatch && bInputsMatch && bOutputsMatch;
		bAllMatch = bAllMatch && bEntryMatch;

		SB.Appendf(
		    TEXT("  [%02d] Name='%s'/'%s' %s  Inputs=%d/%d %s  Outputs=%d/%d %s\n"),
		    i,
		    *FH.Name,
		    *FD.Name,
		    bNameMatch ? TEXT("[ok]") : TEXT("[DIFF]"),
		    FH.InputParamLocations.Num(),
		    FD.InputParamLocations.Num(),
		    bInputsMatch ? TEXT("[ok]") : TEXT("[DIFF]"),
		    FH.NumOutputs,
		    FD.NumOutputs,
		    bOutputsMatch ? TEXT("[ok]") : TEXT("[DIFF]")
		);
	}

	return bAllMatch;
}

/** Print the assembly strings from both paths side-by-side (abbreviated). */
static void AppendAssembly(TStringBuilder<4096>& SB, const FVectorVMCompilationOutput& HLSLcc, const FVectorVMCompilationOutput& DXC)
{
	AppendSection(SB, TEXT("Assembly (HLSLcc)"));
	// Limit output to avoid flooding the log.
	const int32 MaxChars = 2048;
	if (HLSLcc.AssemblyAsString.Len() <= MaxChars)
	{
		SB.Append(*HLSLcc.AssemblyAsString);
	}
	else
	{
		SB.Append(*HLSLcc.AssemblyAsString.Left(MaxChars));
		SB.Appendf(TEXT("\n  ... (%d more chars truncated)"), HLSLcc.AssemblyAsString.Len() - MaxChars);
	}

	AppendSection(SB, TEXT("Assembly (DXC)"));
	if (DXC.AssemblyAsString.Len() <= MaxChars)
	{
		SB.Append(*DXC.AssemblyAsString);
	}
	else
	{
		SB.Append(*DXC.AssemblyAsString.Left(MaxChars));
		SB.Appendf(TEXT("\n  ... (%d more chars truncated)"), DXC.AssemblyAsString.Len() - MaxChars);
	}
}

// ---------------------------------------------------------------------------
// Public entry point
// ---------------------------------------------------------------------------

void ValidateVectorVMBytecode(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, const FVectorVMCompilationOutput& DXCOutput)
{
	// The DXC path's preprocessed text was built with COMPILER_DXC, which changes the shader source HLSLcc would see
	// (e.g. VVM_EXTERN_BEGIN stubs), so the reference compile must preprocess the source the way the VVM_1_0 path does.
	// Defines cannot be removed from an environment; every COMPILER_DXC test in the shaders is by value, so 0 is
	// equivalent to undefined. The vec2-vec4 aliases are left in place, since HLSLcc treats them as float2-float4 anyway.
	FShaderCompilerInput HLSLccInput = Input;
	HLSLccInput.ShaderFormat = FName(TEXT("VVM_1_0"));
	HLSLccInput.Environment.SetDefine(TEXT("COMPILER_DXC"), 0);
	HLSLccInput.Environment.SetDefine(TEXT("COMPILER_HLSLCC"), 1);

	// A ShaderCompileWorker only receives the preprocessed source, not the defines and generated includes needed to
	// preprocess again, so the comparison is only possible when compiling in-process.
	FShaderPreprocessOutput HLSLccPreprocessOutput;
	if (!UE::ShaderCompilerCommon::ExecuteShaderPreprocessingSteps(HLSLccPreprocessOutput, HLSLccInput, HLSLccInput.Environment))
	{
		UE_LOGF(LogVectorVMValidator, Warning,
			"[VVM_Validate] Skipped '%ls': the source could not be preprocessed for HLSLcc (validation needs an in-process compile, e.g. -noshaderworker)",
			*Input.DebugGroupName);
		return;
	}

	FVectorVMCompilationOutput HLSLccOutput;
	const bool bSkipBackendOptimizations = Input.Environment.CompilerFlags.Contains(CFLAG_SkipOptimizations);
	const bool bHLSLccOk = CompileVectorVMShader(HLSLccInput, HLSLccPreprocessOutput, HLSLccOutput, bSkipBackendOptimizations);

	if (!bHLSLccOk)
	{
		UE_LOGF(LogVectorVMValidator, Warning,
			"[VVM_Validate] HLSLcc reference compilation failed for '%ls': %ls",
			*Input.DebugGroupName,
			*HLSLccOutput.Errors);
		return;
	}

	// Build the diff report.
	TStringBuilder<4096> Report;
	Report.Appendf(TEXT("[VVM_Validate] Comparing outputs for '%s'\n"), *Input.DebugGroupName);

	const bool bStatsOk = CompareStats(Report, HLSLccOutput, DXCOutput);
	const bool bConstsOk = CompareConstants(Report, HLSLccOutput, DXCOutput);
	const bool bFuncsOk = CompareExternalFunctions(Report, HLSLccOutput, DXCOutput);

	// Bytecode byte-identity is informational only - register allocation may legitimately differ between the two paths
	// while still being correct.
	CompareBytecode(Report, HLSLccOutput.ByteCode, DXCOutput.ByteCode);

	// The two paths optimize and lay out constants differently, so op, register and constant counts differ on most
	// scripts by design; only a different external function table points at a likely translation problem. Neither
	// result is proof of a bug, so nothing here is logged as an error.
	if (!bFuncsOk)
	{
		AppendAssembly(Report, HLSLccOutput, DXCOutput);
		UE_LOGF(LogVectorVMValidator, Warning,
			"%ls", Report.ToString());
	}
	else
	{
		if (!bStatsOk || !bConstsOk)
		{
			AppendAssembly(Report, HLSLccOutput, DXCOutput);
		}
		UE_LOGF(LogVectorVMValidator, Log,
			"%ls", Report.ToString());
	}
}
