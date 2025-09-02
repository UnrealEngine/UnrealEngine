// Copyright Epic Games, Inc. All Rights Reserved.

#include "NaniteAssemblyBuilder.h"

UNaniteAssemblyBuilder::UNaniteAssemblyBuilder(const FObjectInitializer& Initializer)
	: Super(Initializer)
{
}

int32 UNaniteAssemblyBuilder::AddMaterialSlot(
	UMaterialInterface* Material,
	int32 MaterialSlotGroup,
	FName SlotName
)
{
	if (MaterialSlotGroup < 0 || MaterialSlotGroup >= Builder.NumMaterialSlotGroups())
	{
		return INDEX_NONE;
	}

	const FNaniteAssemblyDataBuilder::FMaterialSlot NewSlot(Material, SlotName, MaterialSlotGroup);
	return Builder.AddMaterialSlot(NewSlot);
}

UNaniteAssemblyBuilder::FAddPartsResult UNaniteAssemblyBuilder::AddParts(
	FSoftObjectPath MeshObjectPath,
	int32 MaterialSlotGroup,
	TArrayView<const FTransform> LocalTransforms
)
{
	check(LocalTransforms.Num() > 0);
	bool bNewPart;
	const int32 PartIndex = Builder.FindOrAddPart(MeshObjectPath, MaterialSlotGroup, bNewPart);
	const int32 FirstNodeIndex = Builder.GetData().Nodes.Num();
	for (const FTransform& Transform : LocalTransforms)
	{
		Builder.AddNode(PartIndex, FTransform3f(Transform));
	}
	return { PartIndex, FirstNodeIndex, bNewPart };
}

int32 UNaniteAssemblyBuilder::MergeMaterialSlot(
	int32 SourceSlotIndex,
	const FNaniteAssemblyDataBuilder::FMaterialSlot& Slot,
	ENaniteAssemblyPartMaterialMerge MergeOption
)
{
	const TArray<FNaniteAssemblyDataBuilder::FMaterialSlot>& DestSlots = Builder.GetMaterialSlots(Slot.MaterialSlotGroup);
	int32 DestSlotIndex = INDEX_NONE;
	switch (MergeOption)
	{
	case ENaniteAssemblyPartMaterialMerge::MergeMaterialIndices:
		DestSlotIndex = SourceSlotIndex;
		break;
	case ENaniteAssemblyPartMaterialMerge::MergeIdenticalSlotNames:
		DestSlotIndex = DestSlots.IndexOfByPredicate([A=Slot.Name] (const auto& B) { return A == B.Name; });
		break;
	case ENaniteAssemblyPartMaterialMerge::MergeIdenticalMaterials:
		DestSlotIndex = DestSlots.IndexOfByPredicate([A=Slot.Material] (const auto& B) { return A == B.Material; });
		break;
	default:
		checkf(false, TEXT("Unhandled merge type!"));
		break;
	}

	if (DestSlotIndex == INDEX_NONE)
	{
		DestSlotIndex = Builder.AddMaterialSlot(Slot);
	}
	else if (DestSlotIndex >= DestSlots.Num())
	{
		Builder.SetNumMaterialSlots(Slot.MaterialSlotGroup, DestSlotIndex + 1);
		Builder.SetMaterialSlot(DestSlotIndex, Slot);
	}

	return DestSlotIndex;
}