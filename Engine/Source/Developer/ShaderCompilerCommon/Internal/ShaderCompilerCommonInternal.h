// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ShaderCompilerCore.h"
#include "HlslParserInternal.h"

namespace UE::ShaderCompilerCommon
{

	extern SHADERCOMPILERCOMMON_API bool RemoveUnusedOutputs(
		const FShaderCompilerInput& CompilerInput,
		FShaderCompilerOutput& CompilerOutput,
		FString& InOutSourceCode,
		FString& InOutEntryPoint,
		TConstArrayView<FStringView> InUsedOutputs,
		TConstArrayView<FStringView> InExceptions,
		TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations
	);

	extern SHADERCOMPILERCOMMON_API bool RemoveUnusedInputs(
		const FShaderCompilerInput& CompilerInput,
		FShaderCompilerOutput& CompilerOutput,
		FStringView InSourceCode,
		FStringView InEntryPointName,
		TConstArrayView<FString> InUsedInputs,
		TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations = {}
	);

}

