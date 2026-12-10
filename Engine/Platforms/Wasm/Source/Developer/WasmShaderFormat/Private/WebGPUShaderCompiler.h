// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FShaderCompilerInput;
struct FShaderCompilerOutput;
class FShaderPreprocessOutput;

namespace UE::WebGPUShaderFormat
{
	void ModifyCompilerInput(FShaderCompilerInput& Input);
	void CompileShader(const FShaderCompilerInput& Input, const FShaderPreprocessOutput& PreprocessOutput, FShaderCompilerOutput& Output);

	// Compiles fixture shaders through the full path and checks their containers; logs and returns the result
	bool RunSelfTest();
}
