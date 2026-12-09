// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Wardrobe/CharacterWardrobeToolConfig.h"

#include "CharacterEditToolsLog.h"

#include "Misc/NotNull.h"

#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollectionPipeline.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterWardrobeToolConfig)

#if WITH_EDITOR
namespace UE::CharacterEditTools::Private
{
	/**
	 * Reads the specification from the pipeline's class default object, which is where pipeline classes author their slots.
	 *
	 * @return the specification, or null if the class has no valid one.
	 */
	static const UMetaHumanCharacterPipelineSpecification* FindPipelineSpecification(TNotNull<const UClass*> InPipelineClass)
	{
		const UMetaHumanCollectionPipeline* PipelineCDO = GetDefault<UMetaHumanCollectionPipeline>(InPipelineClass);
		if (PipelineCDO == nullptr)
		{
			return nullptr;
		}

		// GetSpecification returns TNotNull; decay to a raw pointer so the invalid case is handled uniformly.
		const UMetaHumanCharacterPipelineSpecification* Specification = PipelineCDO->GetSpecification();
		return IsValid(Specification) ? Specification : nullptr;
	}

	/**
	 * Same filter the wardrobe tool applies to visible slots: skips the reserved Character slot, hidden slots, and
	 * virtual slots (which forward to a real slot).
	 */
	static bool IsWardrobeSlot(FName InSlotName, const FMetaHumanCharacterPipelineSlot& InSlot)
	{
		return InSlotName != UE::MetaHuman::CharacterPipelineSlots::Character && InSlot.bVisibleToUser && !InSlot.IsVirtual();
	}
}
#endif // WITH_EDITOR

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

	const UMetaHumanCharacterPipelineSpecification* Specification = UE::CharacterEditTools::Private::FindPipelineSpecification(NewPipelineClass);
	if (Specification == nullptr || Specification->Slots.IsEmpty())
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

		if (!UE::CharacterEditTools::Private::IsWardrobeSlot(SlotName, Slot))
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

TArray<FName> UCharacterWardrobeToolConfig::GetSlotNameOptions() const
{
	TArray<FName> SlotNames;

	const UClass* CatalogPipelineClass = PipelineClass.LoadSynchronous();
	if (CatalogPipelineClass == nullptr)
	{
		return SlotNames;
	}

	const UMetaHumanCharacterPipelineSpecification* Specification = UE::CharacterEditTools::Private::FindPipelineSpecification(CatalogPipelineClass);
	if (Specification == nullptr)
	{
		return SlotNames;
	}

	for (const TPair<FName, FMetaHumanCharacterPipelineSlot>& SlotPair : Specification->Slots)
	{
		if (UE::CharacterEditTools::Private::IsWardrobeSlot(SlotPair.Key, SlotPair.Value))
		{
			SlotNames.Add(SlotPair.Key);
		}
	}

	return SlotNames;
}
#endif // WITH_EDITOR
