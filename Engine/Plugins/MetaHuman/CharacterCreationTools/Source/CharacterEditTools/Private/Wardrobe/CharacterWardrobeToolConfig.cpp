// Copyright Epic Games, Inc. All Rights Reserved.

#include "Wardrobe/CharacterWardrobeToolConfig.h"

#include "CharacterEditToolsLog.h"

#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollectionPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterWardrobeToolConfig)

const FCharacterWardrobeSlotCatalog* UCharacterWardrobeToolConfig::FindSlotCatalog(FName InSlotName) const
{
	return SlotItems.Find(InSlotName);
}

bool UCharacterWardrobeToolConfig::SupportsPipeline(TSubclassOf<UMetaHumanCollectionPipeline> InPipelineClass) const
{
	const UClass* CatalogPipelineClass = PipelineClass.LoadSynchronous();
	return InPipelineClass != nullptr && CatalogPipelineClass != nullptr && InPipelineClass->IsChildOf(CatalogPipelineClass);
}

#if WITH_EDITOR
void UCharacterWardrobeToolConfig::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetMemberPropertyName() != GET_MEMBER_NAME_CHECKED(UCharacterWardrobeToolConfig, PipelineClass))
	{
		return;
	}

	// Re-key SlotItems from the new pipeline's specification (read from the class default object, which is
	// where pipeline classes author their slots). Items of slots that still exist are preserved; entries for
	// slots the new pipeline doesn't have are dropped, and new slots start with an empty catalog.
	const UClass* NewPipelineClass = PipelineClass.LoadSynchronous();
	if (NewPipelineClass == nullptr)
	{
		// Pipeline cleared: leave the map alone so an accidental clear doesn't discard authored items.
		return;
	}

	const UMetaHumanCollectionPipeline* PipelineCDO = GetDefault<UMetaHumanCollectionPipeline>(NewPipelineClass);
	const UMetaHumanCharacterPipelineSpecification* Specification = nullptr;
	if (PipelineCDO != nullptr)
	{
		// GetSpecification returns TNotNull; decay to a raw pointer so the invalid case is handled uniformly.
		Specification = PipelineCDO->GetSpecification();
	}
	if (!IsValid(Specification) || Specification->Slots.IsEmpty())
	{
		UE_LOGF(LogCharacterEditTools, Warning,
			"UCharacterWardrobeToolConfig: pipeline class '%ls' has no valid specification; slot keys were not rebuilt.",
			*NewPipelineClass->GetName());
		return;
	}

	// Build the replacement map first and swap it in: re-keying in place while a details panel is open on
	// this asset can leave the property editor holding references into a map that's mid-rebuild.
	TMap<FName, FCharacterWardrobeSlotCatalog> RebuiltSlotItems;
	RebuiltSlotItems.Reserve(Specification->Slots.Num());

	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Specification->Slots)
	{
		const FName SlotName = SlotPair.Key;
		const FMetaHumanCharacterPipelineSlot& Slot = SlotPair.Value;

		// Same filter the wardrobe tool applies to visible slots: skip the reserved Character slot, hidden
		// slots, and virtual slots (which forward to a real slot).
		if (SlotName == UE::MetaHuman::CharacterPipelineSlots::Character || !Slot.bVisibleToUser || Slot.IsVirtual())
		{
			continue;
		}

		if (const FCharacterWardrobeSlotCatalog* ExistingCatalog = SlotItems.Find(SlotName))
		{
			RebuiltSlotItems.Add(SlotName, *ExistingCatalog);
		}
		else
		{
			RebuiltSlotItems.Add(SlotName);
		}
	}

	SlotItems = MoveTemp(RebuiltSlotItems);
}
#endif // WITH_EDITOR
