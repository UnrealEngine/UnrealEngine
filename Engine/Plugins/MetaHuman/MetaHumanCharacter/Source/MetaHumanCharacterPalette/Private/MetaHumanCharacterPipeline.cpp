// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterPipeline.h"

#include "MetaHumanCharacterPaletteLog.h"
#include "MetaHumanCharacterPipelineSpecification.h"

#include "Logging/StructuredLog.h"

bool FMetaHumanPaletteItemKey::IsValid() const
{
	return !PrincipalAsset.IsNull();
}

FString FMetaHumanPaletteItemKey::ToAssetNameString() const
{
	const FString PrincipalAssetName = PrincipalAsset.IsNull() ? TEXT("NoAsset") : PrincipalAsset.GetAssetName();

	if (Variation != NAME_None)
	{
		return PrincipalAssetName + TEXT("_") + Variation.ToString();
	}
	else
	{
		return PrincipalAssetName;
	}
}

FString FMetaHumanPaletteItemKey::ToDebugString() const
{
	return FString::Format(TEXT("(PrincipalAsset={0},Variation=\"{1}\")"), { PrincipalAsset.ToString(), Variation.ToString() });
}

TArray<FMetaHumanPipelineSlotSelection> UMetaHumanCharacterPipeline::PropagateVirtualSlotSelections(
	const TArray<FMetaHumanPipelineSlotSelection>& Selections,
	TNotNull<const UMetaHumanCharacterPipelineSpecification*> PipelineSpec)
{
	TArray<FMetaHumanPipelineSlotSelection> Result = Selections;

	for (FMetaHumanPipelineSlotSelection& Selection : Result)
	{
		TOptional<FName> ResolvedSlotName = PipelineSpec->ResolveRealSlotName(Selection.SlotName);
		if (!ResolvedSlotName.IsSet())
		{
			UE_LOGFMT(LogMetaHumanCharacterPalette, Error, "Failed to resolve virtual slot {VirtualSlot} to a real slot on specification {PipelineSpec}",
				Selection.SlotName.ToString(), PipelineSpec->GetPathName());

			// This selection will be dropped from the result and only the valid selections will be returned
			continue;
		}

		Selection.SlotName = ResolvedSlotName.GetValue();
	}

	return Result;
}
