// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ShaderCompilerCore.h"
#include "HlslParserInternal.h"
#include "SpirvReflectCommon.h"
#include "ShaderConductorContext.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <objidl.h>  // For IMalloc
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace UE::ShaderCompilerCommon
{

	/**
	 * Rewrites the given source to drop outputs the next stage does not read, wrapping the original entry point in a generated
	 * one. On success OutSourceCode and OutEntryPoint hold the rewritten source and entry point. On failure both are left
	 * untouched and a summary error naming InShaderName, plus the parse errors, are appended to OutErrors.
	 * The inputs are read in full before either output is written, so a caller may pass the same object for an input and its
	 * corresponding output to rewrite in place.
	 */
	extern SHADERCOMPILERCOMMON_API bool RemoveUnusedOutputs(
		FStringView InSourceCode,
		FStringView InEntryPointName,
		TConstArrayView<FStringView> InUsedOutputs,
		TConstArrayView<FStringView> InExceptions,
		TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations,
		FStringView InShaderName,
		FString& OutSourceCode,
		FString& OutEntryPoint,
		TArray<FShaderCompilerError>& OutErrors
	);

	/**
	 * Rewrites the given source to drop inputs the shader does not read, wrapping the original entry point in a generated one.
	 * On success OutSourceCode and OutEntryPoint hold the rewritten source and entry point. On failure both are left
	 * untouched and a summary error naming InShaderName, plus the parse errors, are appended to OutErrors.
	 * The inputs are read in full before either output is written, so a caller may pass the same object for an input and its
	 * corresponding output to rewrite in place.
	 */
	extern SHADERCOMPILERCOMMON_API bool RemoveUnusedInputs(
		FStringView InSourceCode,
		FStringView InEntryPointName,
		TConstArrayView<FString> InUsedInputs,
		TConstArrayView<UE::HlslParser::FScopedDeclarations> InScopedDeclarations,
		FStringView InShaderName,
		FString& OutSourceCode,
		FString& OutEntryPoint,
		TArray<FShaderCompilerError>& OutErrors
	);

#if PLATFORM_WINDOWS
	// Get an IMalloc to overload DXC's allocator with our own in Windows
	extern SHADERCOMPILERCOMMON_API IMalloc* GetDxcMalloc();
#endif

	extern SHADERCOMPILERCOMMON_API FSpecializationConstantData ProcessSpirvSpecializationConstants(
		const FShaderCompilerInput& Input,
		CrossCompiler::FShaderConductorContext& CompilerContext,
		spv_reflect::ShaderModule& Reflection,
		const FSpirvReflectBindings& UnspecializedBindings,
		FShaderCompilerOutput& Output);
}

