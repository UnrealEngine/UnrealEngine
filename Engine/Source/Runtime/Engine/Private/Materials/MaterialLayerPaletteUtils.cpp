// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialLayerPaletteUtils.h"

#if WITH_EDITOR

#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialFunctionMaterialLayerBlendInstance.h"
#include "Materials/MaterialFunctionMaterialLayerInstance.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInstanceBuildData.h"
#include "StaticParameterSet.h"

#define LOCTEXT_NAMESPACE "MaterialLayerPalette"

namespace UE::MaterialLayers::PaletteUtilsPrivate
{
	/** Returns InEntry as a function instance of the class its list holds, or null. */
	static UMaterialFunctionInstance const* CastEntry(UMaterialFunctionInterface const* InEntry, const bool bInIsBlend)
	{
		if (bInIsBlend)
		{
			return Cast<UMaterialFunctionMaterialLayerBlendInstance>(InEntry);
		}
		return Cast<UMaterialFunctionMaterialLayerInstance>(InEntry);
	}

	static void ValidateEntries(TArray<TObjectPtr<UMaterialFunctionInterface>> const& InEntries, const bool bInIsBlend, TArray<FText>& OutErrors)
	{
		const FText Kind = bInIsBlend ? LOCTEXT("BlendKind", "Blend") : LOCTEXT("LayerKind", "Layer");
		for (int32 Index = 0; Index < InEntries.Num(); ++Index)
		{
			UMaterialFunctionInterface const* EntryInterface = InEntries[Index];
			if (!EntryInterface)
			{
				OutErrors.Add(FText::Format(LOCTEXT("NullEntry", "{0} {1} is empty."), Kind, Index));
				continue;
			}

			const FText EntryName = FText::FromString(EntryInterface->GetPathName());

			// A duplicate compiles the same case twice.
			const int32 FirstIndex = InEntries.IndexOfByKey(InEntries[Index]);
			if (FirstIndex != Index)
			{
				OutErrors.Add(FText::Format(LOCTEXT("EntryDuplicate", "{0} {1} ({2}) is a duplicate of {0} {3}. Each entry can be listed only once."), Kind, Index, EntryName, FirstIndex));
			}

			UMaterialFunctionInstance const* Entry = CastEntry(EntryInterface, bInIsBlend);
			if (!Entry)
			{
				OutErrors.Add(FText::Format(LOCTEXT("EntryWrongClass", "{0} {1} ({2}) is not a material {3} instance."), Kind, Index, EntryName,
					bInIsBlend ? LOCTEXT("BlendClassName", "layer blend") : LOCTEXT("LayerClassName", "layer")));
				continue;
			}

			if (!Entry->bFinal)
			{
				OutErrors.Add(FText::Format(LOCTEXT("EntryNotFinal", "{0} {1} ({2}) is not final."), Kind, Index, EntryName));
			}
		}
	}
}

bool UE::MaterialLayers::ValidatePalette(UMaterialInstance const& InInstance, FMaterialLayerPalette const& InPalette, TArray<FText>& OutErrors)
{
	const int32 NumErrorsBefore = OutErrors.Num();
	const FText InstanceName = FText::FromString(InInstance.GetPathName());

	if (!InInstance.bFinal)
	{
		OutErrors.Add(FText::Format(LOCTEXT("PaletteNotFinal", "{0} is not final, only a final material instance can declare a material layer palette."), InstanceName));
	}

	if (!InInstance.GetPartial<FMaterialInstanceBuildData>().IsStaticPermutationAllowedForCandidateParent(InInstance.Parent))
	{
		OutErrors.Add(FText::Format(LOCTEXT("PermutationsDisallowed", "{0}: its parent {1} does not allow static permutations, which a material layer palette is."),
			InstanceName, FText::FromString(GetPathNameSafe(InInstance.Parent))));
	}

	PaletteUtilsPrivate::ValidateEntries(InPalette.Layers, false, OutErrors);
	PaletteUtilsPrivate::ValidateEntries(InPalette.Blends, true, OutErrors);

	return OutErrors.Num() == NumErrorsBefore;
}

bool UE::MaterialLayers::SetMaterialLayerPalette(UMaterialInstance& InOutInstance, FMaterialLayerPalette const& InPalette, TArray<FText>& OutErrors)
{
	// Removing a palette is always allowed, also from an instance that is no longer final.
	if (!InPalette.IsEmpty() && !ValidatePalette(InOutInstance, InPalette, OutErrors))
	{
		return false;
	}

	FStaticParameterSet NewParameters = InOutInstance.GetStaticParameters();
	NewParameters.MaterialLayerPalette = InPalette;

	SortPaletteEntries(NewParameters.MaterialLayerPalette);

	InOutInstance.UpdateStaticPermutation(NewParameters);
	return true;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITOR
