// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"

struct FMetaHumanMaterialParameter;
struct FMetaHumanCrowdOutfitCustomDataFormat;
struct FMetaHumanCrowdOutfitInstancedMaterial;
struct FInstancedPropertyBag;

namespace UE::MetaHuman::MaterialUtils
{
	/**
	 * Updates per-instance custom data floats for instanced mesh material slots.
	 *
	 * @param InMaterialParameters                   Parameter definitions from the source pipeline.
	 * @param InInstancedComponentOverrideMaterials  Per-slot instanced material configuration, keyed
	 *                                               by material slot name.
	 * @param InPropertyBag                          Current parameter values.
	 * @param OutCustomData                          Custom data float array to write into.
	 */
	void SetInstanceParametersOnCustomData(
		const TArray<FMetaHumanMaterialParameter>& InMaterialParameters,
		const TMap<FName, FMetaHumanCrowdOutfitInstancedMaterial>& InInstancedComponentOverrideMaterials,
		const FInstancedPropertyBag& InPropertyBag,
		TArrayView<float> OutCustomData);

	/**
	 * Returns a copy of InParameters containing only entries whose SlotTarget is supported by the
	 * crowd pipelines.
	 * 
	 * If bLogWarningOnFilter is true, logs a warning for each parameter that is filtered out.
	 */
	TArray<FMetaHumanMaterialParameter> FilterToCrowdSupportedParameters(
		TConstArrayView<FMetaHumanMaterialParameter> InParameters,
		bool bLogWarningOnFilter = false,
		const FString& InContextForLogging = TEXT(""));

	/**
	 * Computes the number of custom data floats required to hold every parameter described
	 * by InFormatMap.
	 */
	int32 ComputeCustomDataSize(
		const TMap<FName, FMetaHumanCrowdOutfitCustomDataFormat>& InFormatMap);
}
