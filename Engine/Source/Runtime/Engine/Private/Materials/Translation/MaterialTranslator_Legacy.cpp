// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Translates materials to HLSL with the legacy FHLSLMaterialTranslator.

#include "Materials/Translation/MaterialTranslator.h"

#if WITH_EDITOR

#include "MaterialShaderType.h"
#include "MaterialShared.h"
#include "Materials/HLSLMaterialTranslator.h"
#include "Materials/MaterialShaderMapKey.h"
#include "Materials/MaterialSharedBuild.h"
#include "ShaderCompiler.h"

// Drives the legacy HLSL translator for materials that do not use the MIR path.
// FHLSLMaterialTranslator is single-use: after Translate() returns RetryWithoutDDC we
// placement-new a fresh instance on the same storage to avoid a heap allocation.
bool TranslateMaterialToHLSL_Legacy(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment, bool& bOutWasCacheHit)
{
	const FMaterialShaderMapId& ShaderMapId = *Params.ShaderMapId;
	FUtf8String DDCKeyString = GetMaterialShaderMapKeyString(ShaderMapId, FConservativeShaderParameters(Params.Material), Params.Material->GetShaderPlatform(), false);
	// The DDC key does not encode validation mode and validation mode translation forces DDC off.
	const bool bDisableDDC = Params.bForceDisableTranslationDDC || Params.bValidationMode;

	FHLSLMaterialTranslator Translator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
	Translator.EnableValidationMode(Params.bValidationMode);
	EHLSLMaterialTranslatorResult Result = Translator.Translate(bDisableDDC);

	if (Result == EHLSLMaterialTranslatorResult::RetryWithoutDDC)
	{
		OutCompilationOutput = {};
		Translator.~FHLSLMaterialTranslator();
		new (&Translator) FHLSLMaterialTranslator(Params.Material, OutCompilationOutput, *Params.StaticParameters, Params.Material->GetShaderPlatform(), Params.Material->GetQualityLevel(), ShaderMapId.FeatureLevel, Params.TargetPlatform, &ShaderMapId.SubstrateCompilationConfig, DDCKeyString);
		Translator.EnableValidationMode(Params.bValidationMode);
		Result = Translator.Translate(true);
	}

	// Reflects the attempt that produced the results: a RetryWithoutDDC re-run forces DDC off, so this is false whenever
	// the material was translated.
	bOutWasCacheHit = Translator.WasResultRetrievedFromDDC();

	if (Result != EHLSLMaterialTranslatorResult::Success)
	{
		return false;
	}

	OutMaterialEnvironment = new FSharedShaderCompilerEnvironment(Params.Material->GetDebugGroupName());
	OutMaterialEnvironment->TargetPlatform = Params.TargetPlatform;
	Translator.GetMaterialEnvironment(Params.Material->GetShaderPlatform(), *OutMaterialEnvironment);

	// Register under the virtual path that .usf shaders #include; the exact path is hardcoded in the base shader files.
	FString MaterialShaderCode = Translator.GetMaterialShaderCode();
	OutMaterialEnvironment->IncludeVirtualPathToContentsMap.Add(TEXT("/Engine/Generated/Material.ush"), MoveTemp(MaterialShaderCode));

	return true;
}

#endif // WITH_EDITOR
