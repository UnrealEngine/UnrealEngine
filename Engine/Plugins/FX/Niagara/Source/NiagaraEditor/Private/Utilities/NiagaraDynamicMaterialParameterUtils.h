// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UMaterial;
class UMaterialInterface;
class UNiagaraRendererProperties;
class FNiagaraEmitterInstance;

namespace NiagaraDynamicMaterialParameterUtils
{
	/** Transient provenance for a selected renderer material; not retained by stack widgets. */
	struct FMaterialSource
	{
		UNiagaraRendererProperties* Renderer = nullptr;
		int32 RendererIndex = INDEX_NONE;
		UMaterialInterface* MaterialInterface = nullptr;
		UMaterial* BaseMaterial = nullptr;
	};

	/** Transient material collection for graph traversal and renderer attribution. */
	struct FRendererMaterials
	{
		/** Unique base materials in first-seen renderer order. */
		TArray<UMaterial*> BaseMaterials;
		/** Every selected renderer/material assignment in renderer order. */
		TArray<FMaterialSource> Sources;
	};

	using FAliasMaterials = TMap<FName, TArray<UMaterial*>>;

	/**
	 * Collects base materials and their renderer sources.
	 * Selects the first valid base material per enabled renderer and deduplicates base materials.
	 * Source records retain every selected renderer and assigned material interface.
	 */
	FRendererMaterials GetMaterialsFromRenderers(TArrayView<UNiagaraRendererProperties* const> Renderers, const FNiagaraEmitterInstance* EmitterInstance);

	/** Builds renderer/material labels in source order, disambiguating repeated names. */
	TArray<FString> GetMaterialSourceLabels(TConstArrayView<FMaterialSource> Sources);

	/** Formats sorted aliases with all contributing renderer/material sources. */
	FText GetDynamicParameterAliasTooltip(int32 ParameterIndex, int32 ParameterChannel, const FAliasMaterials& AliasMaterials, TConstArrayView<FMaterialSource> Sources, TConstArrayView<FString> SourceLabels);

	/**
	 * Searches the given materials for a UMaterialExpressionDynamicParameter node
	 * whose ParameterIndex matches InParameterIndex, and returns the default value
	 * for InParameterChannel (0=R, 1=G, 2=B, 3=A) from the node's DefaultValue.
	 */
	TOptional<float> GetDynamicParameterDefaultValue(TArrayView<UMaterial* const> Materials, int32 InParameterIndex, int32 InParameterChannel);
}
