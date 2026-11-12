// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"  // TArray, FString
#include "MaterialQualityLevel.h"
#include "RHIFeatureLevel.h"           // ERHIFeatureLevel
#include "SceneTypes.h"                // EMaterialQualityLevel, TRefCountPtr
#include "Templates/FunctionFwd.h"     // TFunctionRef
#include "UObject/ObjectPtr.h"         // TObjectPtr

class FMaterial;
class ITargetPlatform;
class UMaterialExpression;
class FMaterialCompilationOutput;
struct FMaterialInsights;
class FMaterialShaderMapId;
class FShaderKeyGenerator;
struct FSharedShaderCompilerEnvironment;
struct FStaticParameterSet;
namespace MIR { class FModule; }

// Parameters for translating a material graph to MIR and/or HLSL.
struct FTranslateMaterialParams
{
	// The material being translated. Drives platform, blend mode, preview state, and profile.
	FMaterial* Material = nullptr;

	const ITargetPlatform* TargetPlatform = nullptr;
	ERHIFeatureLevel::Type FeatureLevel = ERHIFeatureLevel::Num;
	EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;
	const FStaticParameterSet* StaticParameters = nullptr;

	// Preview expression when translating a material graph node preview; null otherwise.
	UMaterialExpression* PreviewExpression = nullptr;

	// Output pin index on PreviewExpression to source the preview value from. Unused when PreviewExpression is null.
	int32 PreviewOutputIndex = 0;

	// Writes the preview value raw, without gamma encoding and clamp (FMaterial::IsMaterialGraphPreviewLinear).
	bool bPreviewLinear = false;

	// Required by TranslateMaterialToHLSL for path dispatch and the legacy translator.
	const FMaterialShaderMapId* ShaderMapId = nullptr;

	// Mirrors FMaterial::AllowPixelDepthOffset.
	bool bAllowPixelDepthOffset = true;

	// Receives MIR and HLSL translation diagnostics; null means insights are not collected.
	FMaterialInsights* TargetInsights = nullptr;

	// Optional; if non-null, populated with error strings and offending expressions on failure.
	// Honoured by the MIR path only. The legacy translator writes errors to FMaterial directly.
	TArray<FString>* OutCompileErrors = nullptr;
	TArray<TObjectPtr<UMaterialExpression>>* OutErrorExpressions = nullptr;

	// Broadens translation to type check branches that the target configuration would not select.
	bool bValidationMode = false;

	// Forces the translation DDC off for this call.
	bool bForceDisableTranslationDDC = false;

	// Runs the legacy compatibility pass even when the material has no unsaved edits. Set by data validation.
	bool bForceLegacyCompatibilityValidation = false;
};

// Builds the MIR module for the given material. Returns true on success.
// On failure, any non-null Out* arrays in Params are populated with error details,
// and OutModule contains the errors accessible via GetErrors().
bool TranslateMaterialToMIR(const FTranslateMaterialParams& Params, MIR::FModule& OutModule, FMaterialCompilationOutput& OutCompilationOutput);

// Builds HLSL for the given material, using either the MIR or legacy path based on
// Params.ShaderMapId->bUsingNewHLSLGenerator. Returns true on success.
// Populates OutCompilationOutput and OutMaterialEnvironment (including the generated Material.ush).
bool TranslateMaterialToHLSL(const FTranslateMaterialParams& Params, FMaterialCompilationOutput& OutCompilationOutput, TRefCountPtr<FSharedShaderCompilerEnvironment>& OutMaterialEnvironment);

// Appends the material IR translation version to the shader key generation so that changing the MIR version triggerrs
// shader recompilation.
void AppendMaterialIRTranslationVersion(FShaderKeyGenerator& KeyGen);

// Caches every owner of an editor bulk recompile (preview platform switch, quality change), typically one UMaterial
// or UMaterialInstance each, with their translation DDC lookups batched.
// The first NumLeadingOwners (default materials) are cached completely before the rest begin.
void CacheMaterialsForBulkRecompile(int32 NumOwners, int32 NumLeadingOwners, TFunctionRef<void(int32 OwnerIndex)> BeginOwner, TFunctionRef<void(int32 OwnerIndex)> FinishOwner);

// Recaches every material after a translator setting change.
void RecacheAllMaterialsForTranslatorChange();

#endif // WITH_EDITOR
