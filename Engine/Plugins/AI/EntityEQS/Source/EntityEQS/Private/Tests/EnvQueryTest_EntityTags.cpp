// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/EnvQueryTest_EntityTags.h"

#include "Entity.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "Tag.h"
#include "VerseTagTypeInfo.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryTest_EntityTags)

#define LOCTEXT_NAMESPACE "EnvQueryTest_EntityTags"

namespace UE::EntityEQS::Private
{
	bool EntityContainsTag(const verse::entity& Entity, const FVerseTagTypeInfo& TagTypeInfo)
	{
		// castable_subtype asserts on a type that is not a verse::tag. Authored containers can hold blank entries,
		// and IsValid() also accepts UVerseTagBase classes that are not verse::tag (for example UVerseTagBase itself).
		if (!TagTypeInfo.IsValid())
		{
			return false;
		}

		const UClass* TagClass = TagTypeInfo.GetInternalType();
		if (!TagClass || !TagClass->IsChildOf(verse::tag::StaticClass()))
		{
			return false;
		}

		const TOptional<EVerseTrue> Contains = Entity.ContainsTag(verse::castable_subtype<verse::tag>(TagTypeInfo.GetInternalType()));
		return Contains.IsSet() && Contains.GetValue() == EVerseTrue::Value;
	}

	/** A null Entity is an entity that is gone, and has no tags. */
	bool EntityMatchesTags(const verse::entity* Entity, const FVerseTagTypeInfoContainer& Tags, EEnvQueryEntityTagsMatch MatchMode)
	{
		const bool bMatchAll = MatchMode == EEnvQueryEntityTagsMatch::All;
		for (auto It = Tags.CreateTypeInfoIterator(); It; ++It)
		{
			const bool bContainsTag = Entity && EntityContainsTag(*Entity, *It);
			if (bContainsTag != bMatchAll)
			{
				return bContainsTag;
			}
		}

		// An empty container matches every entity in All mode and no entity in Any mode.
		return bMatchAll;
	}
}

UEnvQueryTest_EntityTags::UEnvQueryTest_EntityTags()
{
	Cost = EEnvTestCost::Low;
	ValidItemType = UEnvQueryItemType_Entity::StaticClass();
	SetWorkOnFloatValues(false);
}

void UEnvQueryTest_EntityTags::RunTest(FEnvQueryInstance& QueryInstance) const
{
	UObject* QueryOwner = QueryInstance.Owner.Get();
	if (QueryOwner == nullptr)
	{
		return;
	}

	BoolValue.BindData(QueryOwner, QueryInstance.QueryID);
	const bool bWantsMatch = BoolValue.GetValue();

	for (FEnvQueryInstance::ItemIterator It(this, QueryInstance); It; ++It)
	{
		const verse::entity* Entity = Cast<verse::entity>(GetItemObject(QueryInstance, It.GetIndex()));
		const bool bMatches = UE::EntityEQS::Private::EntityMatchesTags(Entity, Tags, MatchMode);
		It.SetScore(TestPurpose, FilterType, bMatches, bWantsMatch);
	}
}

FText UEnvQueryTest_EntityTags::GetDescriptionDetails() const
{
	const FText MatchModeText = MatchMode == EEnvQueryEntityTagsMatch::All
		? LOCTEXT("EntityTagsMatchAll", "all of")
		: LOCTEXT("EntityTagsMatchAny", "any of");

	return FText::Format(LOCTEXT("EntityTagsDescription", "has {0}: {1}"), MatchModeText, FText::FromString(Tags.ToString()));
}

#undef LOCTEXT_NAMESPACE
