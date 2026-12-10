// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A shader type of our own would end up in the global shader map of every editor, so the types exist in the test process only.
#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "RenderCookerTestShaders.h"

#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/Paths.h"

namespace UE::Cook::Tests
{

IMPLEMENT_GLOBAL_SHADER(FRenderCookerTestVS, "/RenderCookerTests/Test.usf", "MainVS", SF_Vertex);
IMPLEMENT_GLOBAL_SHADER(FRenderCookerTestPS, "/RenderCookerTests/Test.usf", "MainPS", SF_Pixel);

FRenderCookerTestVS::FRenderCookerTestVS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
	: FGlobalShader(Initializer)
{
}

FRenderCookerTestPS::FRenderCookerTestPS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
	: FGlobalShader(Initializer)
{
}

bool FRenderCookerTestPS::ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
{
	return FPermutationDomain(Parameters.PermutationId).Get<FTestIndex>() != GSkippedTestPermutation;
}

ITargetPlatform* GetTestTargetPlatform()
{
	return GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
}

TArray<FName> GetTestShaderFormats()
{
	TArray<FName> Formats;
	GetTestTargetPlatform()->GetAllTargetedShaderFormats(Formats);
	return Formats;
}

FString MakeTestOutputDirectory()
{
	return FPaths::ConvertRelativePathToFull(FPaths::CreateTempFilename(*FPaths::EngineIntermediateDir(), TEXT("RenderCookerTests"), TEXT("")));
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
