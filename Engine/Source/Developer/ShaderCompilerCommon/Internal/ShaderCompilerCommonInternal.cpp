// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderCompilerCommonInternal.h"
#include "HlslParserInternal.h"


namespace UE::ShaderCompilerCommon
{

bool RemoveUnusedOutputs(
	const FShaderCompilerInput& CompilerInput,
	FShaderCompilerOutput& CompilerOutput,
	FString& InOutSourceCode,
	FString& InOutEntryPoint,
	TConstArrayView<FStringView> InUsedOutputs,
	TConstArrayView<FStringView> InExceptions,
	TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations)
{
	TArray<FString> HlslParserErrors;
	if (!UE::HlslParser::RemoveUnusedOutputs(InOutSourceCode, InUsedOutputs, InExceptions, InScopedDeclarations, InOutEntryPoint, HlslParserErrors))
	{
		CompilerOutput.bInterpolatorRemovalFailed = true;
		CompilerOutput.Errors.Add(FShaderCompilerError(FString::Printf(TEXT("Failed to remove unused outputs from shader: %s"), *CompilerInput.GenerateShaderName())));
		for (FString& Error : HlslParserErrors)
		{
			CompilerOutput.Errors.Add(FShaderCompilerError(MoveTemp(Error)));
		}
		return false;
	}
	else
	{
		// Unused interpolators were removed, so HlslParser generated new HLSL with a new entry point that wraps the original entry point.
		CompilerOutput.ModifiedShaderSource = InOutSourceCode;
		CompilerOutput.ModifiedEntryPointName = InOutEntryPoint;
		return true;
	}
}

bool RemoveUnusedInputs(
	const FShaderCompilerInput& CompilerInput,
	FShaderCompilerOutput& CompilerOutput,
	FStringView InSourceCode,
	FStringView InEntryPointName,
	TConstArrayView<FString> InUsedInputs,
	TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations)
{
	TArray<FString> HlslParserErrors;
	FString ModifiedSourceCode(InSourceCode);
	FString ModifiedEntryPoint(InEntryPointName);
	const TArray<FStringView> InUsedInputsView(MakeArrayView(InUsedInputs));
	if (!UE::HlslParser::RemoveUnusedInputs(ModifiedSourceCode, InUsedInputsView, InScopedDeclarations, ModifiedEntryPoint, HlslParserErrors))
	{
		CompilerOutput.bInterpolatorRemovalFailed = true;
		CompilerOutput.Errors.Add(FShaderCompilerError(FString::Printf(TEXT("Failed to remove unused inputs from shader: %s"), *CompilerInput.GenerateShaderName())));
		for (FString& Error : HlslParserErrors)
		{
			CompilerOutput.Errors.Add(FShaderCompilerError(MoveTemp(Error)));
		}
		return false;
	}
	else
	{
		// Unused interpolators were removed, so HlslParser generated new HLSL with a new entry point that wraps the original entry point.
		CompilerOutput.ModifiedShaderSource = MoveTemp(ModifiedSourceCode);
		CompilerOutput.ModifiedEntryPointName = MoveTemp(ModifiedEntryPoint);
		return true;
	}
}

} // UE::ShaderCompilerCommon

