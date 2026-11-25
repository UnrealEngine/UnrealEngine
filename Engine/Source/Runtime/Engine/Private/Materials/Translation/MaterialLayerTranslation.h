// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "MaterialShared.h"
#include "Materials/Translation/MaterialReferencedTextures.h"
#include "RHIShaderPlatform.h"
#include "SceneTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "MaterialLayerTranslation.generated.h"

class ITargetPlatform;
class UMaterialExpression;
class UMaterialFunctionInterface;

#if WITH_EDITORONLY_DATA

// How to fill the buffer of a layer: the uniforms the layer reads, and the textures they refer to.
USTRUCT()
struct FMaterialLayerUniformLayout
{
	GENERATED_BODY()

	// The numeric parameters, preshaders, textures and virtual texture stacks of the layer. Not reflected, it holds no
	// object references (parameter collections are referenced by id, textures by index into ReferencedTextures).
	FUniformExpressionSet UniformExpressionSet;

	// The textures and texture collections the texture indices of UniformExpressionSet point into.
	// The layer owns this list, it is not the referenced textures of any material.
	UPROPERTY()
	FMaterialReferencedTextures ReferencedTextures;
};

// What a layer needs from the palette it runs in. Other inputs of the material being rendered (vertex color, positions,
// scene textures, primitive data, etc) are not tracked yet, so a layer reading them translates without reporting them.
USTRUCT()
struct FMaterialLayerRequiredInputs
{
	GENERATED_BODY()

	// Bit k is set when the layer reads texture coordinate k, including through an unconnected coordinates pin.
	UPROPERTY()
	uint32 TexCoordMask = 0;

	// Number of virtual texture feedback requests the layer stores.
	UPROPERTY()
	int32 NumVirtualTextureFeedbackRequests = 0;
};

// The result of translating one layer root on its own.
//
// It references the textures of the layer, and does not keep them alive on its own: an owner that keeps it holds it as a
// UPROPERTY, or reports it from its AddReferencedObjects with
// Collector.AddPropertyReferencesWithStructARO(FMaterialLayerTranslation::StaticStruct(), &Translation). Members added
// here that reference objects must be UPROPERTYs, so that both ways keep reporting them.
USTRUCT()
struct FMaterialLayerTranslation
{
	GENERATED_BODY()

	UPROPERTY()
	FMaterialLayerUniformLayout UniformLayout;

	UPROPERTY()
	FMaterialLayerRequiredInputs RequiredInputs;
};

#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR

// Parameters for translating a layer root.
struct FTranslateMaterialLayerParams
{
	// The material function translated as the root of the graph, typically a layer or blend function instance. Its
	// single output must be a MaterialAttributes value, and its parameter overrides apply to the whole graph.
	UMaterialFunctionInterface* LayerRoot = nullptr;

	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	const ITargetPlatform* TargetPlatform = nullptr;
	EMaterialQualityLevel::Type QualityLevel = EMaterialQualityLevel::Num;

	// Optional, populated with error strings and offending expressions on failure.
	TArray<FString>* OutCompileErrors = nullptr;
	TArray<TObjectPtr<UMaterialExpression>>* OutErrorExpressions = nullptr;
};

namespace MaterialTranslation
{

// Translates a layer root on its own, with no material in the path: the attributes its MaterialAttributes output
// carries are evaluated in the pixel and the compute stage. The result only depends on the layer root and the
// translation target, not on the material the layer ends up in. Game thread only. Returns whether the translation
// succeeded, on failure any non-null Out* array in InParams is populated with error details.
//
// The translation reads the layer root and every object reachable from it (nested functions, function instance
// overrides, textures, parameter collections) without keeping them alive, so the caller keeps the layer root alive
// until it returns. OutTranslation is reset on entry and only receives the result once the translation is complete.
bool TranslateMaterialLayer(FTranslateMaterialLayerParams const& InParams, FMaterialLayerTranslation& OutTranslation);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
