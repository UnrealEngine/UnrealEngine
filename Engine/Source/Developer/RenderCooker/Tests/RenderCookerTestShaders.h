// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "GlobalShader.h"
#include "ShaderPermutation.h"

class ITargetPlatform;

namespace UE::Cook::Tests
{

inline constexpr int32 GNumTestPermutations = 3;
// The permutation the pixel shader does not compile.
inline constexpr int32 GSkippedTestPermutation = 1;

class FTestIndex : SHADER_PERMUTATION_INT("TEST_INDEX", GNumTestPermutations);

// The global shader types a project would declare: the process compiles and cooks them with the ones of the engine.
class FRenderCookerTestVS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRenderCookerTestVS);

public:
	using FPermutationDomain = TShaderPermutationDomain<FTestIndex>;

	FRenderCookerTestVS() = default;
	FRenderCookerTestVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer);
};

class FRenderCookerTestPS : public FGlobalShader
{
	DECLARE_GLOBAL_SHADER(FRenderCookerTestPS);

public:
	using FPermutationDomain = TShaderPermutationDomain<FTestIndex>;

	FRenderCookerTestPS() = default;
	FRenderCookerTestPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer);

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

ITargetPlatform* GetTestTargetPlatform();
TArray<FName> GetTestShaderFormats();
// A directory no other cook has written to. The caller deletes it.
FString MakeTestOutputDirectory();

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
