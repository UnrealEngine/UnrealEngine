// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorTagFunctions.h"

#include "ActorEntitySubsystem.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "TagComponent.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

namespace verse
{
namespace ActorTagFunctions
{

namespace
{
	const UVerseTagMarkupComponent* FindAuthoredTags(const AActor* Actor)
	{
		return Actor ? Actor->FindComponentByClass<UVerseTagMarkupComponent>() : nullptr;
	}

	bool EntityContainsTag(const verse::entity* Entity, const FVerseTagTypeInfo& TagTypeInfo)
	{
		// castable_subtype asserts on an invalid type, and authored containers can hold blank entries.
		if (!TagTypeInfo.IsValid())
		{
			return false;
		}

		const TOptional<EVerseTrue> Contains = Entity->ContainsTag(verse::castable_subtype<verse::tag>(TagTypeInfo.GetInternalType()));
		return Contains.IsSet() && Contains.GetValue() == EVerseTrue::Value;
	}
}

entity* FindTagOwningEntity(const AActor* Actor)
{
	if (!Actor)
	{
		return nullptr;
	}

	UActorEntitySubsystem* InteropSubsystem = UActorEntitySubsystem::Get(Actor);
	if (!InteropSubsystem)
	{
		return nullptr;
	}

	// An entity without a tag_component exists for some other reason, and the authored tags are still
	// authoritative.
	entity* Entity = InteropSubsystem->FindEntityForActor(const_cast<AActor*>(Actor), /*bAllowCreateEntity=*/false);
	return (Entity && Entity->GetComponentByType<tag_component>() != nullptr) ? Entity : nullptr;
}

bool ContainsTag(const AActor* Actor, const FVerseTagTypeInfo& TagTypeInfo)
{
	if (const entity* Entity = FindTagOwningEntity(Actor))
	{
		return EntityContainsTag(Entity, TagTypeInfo);
	}

	if (const UVerseTagMarkupComponent* AuthoredTags = FindAuthoredTags(Actor))
	{
		return AuthoredTags->ContainsTag(TagTypeInfo);
	}

	return false;
}

bool ContainsAllTags(const AActor* Actor, const FVerseTagTypeInfoContainer& TagTypeInfos)
{
	if (const entity* Entity = FindTagOwningEntity(Actor))
	{
		for (auto It = TagTypeInfos.CreateTypeInfoIterator(); It; ++It)
		{
			if (!EntityContainsTag(Entity, *It))
			{
				return false;
			}
		}

		return true;
	}

	if (const UVerseTagMarkupComponent* AuthoredTags = FindAuthoredTags(Actor))
	{
		return AuthoredTags->ContainsAllTags(TagTypeInfos);
	}

	// has_tags documents an empty tag_types as succeeding, so having no store at all cannot fail it.
	return TagTypeInfos.Num() == 0;
}

bool ContainsAnyTag(const AActor* Actor, const FVerseTagTypeInfoContainer& TagTypeInfos)
{
	if (const entity* Entity = FindTagOwningEntity(Actor))
	{
		for (auto It = TagTypeInfos.CreateTypeInfoIterator(); It; ++It)
		{
			if (EntityContainsTag(Entity, *It))
			{
				return true;
			}
		}

		return false;
	}

	if (const UVerseTagMarkupComponent* AuthoredTags = FindAuthoredTags(Actor))
	{
		return AuthoredTags->ContainsAnyTag(TagTypeInfos);
	}

	return false;
}

void GetTagTypeInfos(const AActor* Actor, FVerseTagTypeInfoContainer& OutTagTypeInfos)
{
	if (const entity* Entity = FindTagOwningEntity(Actor))
	{
		if (const tag_component* TagComponent = Entity->GetComponentByType<tag_component>())
		{
			// The runtime store holds tag instances, so the same type can appear more than once; report types.
			TSet<FVerseTagTypeInfo> UniqueTagTypes;
			for (auto It = TagComponent->CreateTypeInfoIterator(); It; ++It)
			{
				bool bAlreadySeen = false;
				UniqueTagTypes.Add(*It, &bAlreadySeen);
				if (!bAlreadySeen)
				{
					OutTagTypeInfos.AddTag(*It);
				}
			}
		}

		return;
	}

	if (const UVerseTagMarkupComponent* AuthoredTags = FindAuthoredTags(Actor))
	{
		AuthoredTags->GetTagTypeInfos(OutTagTypeInfos);
	}
}

} // namespace ActorTagFunctions
} // namespace verse
