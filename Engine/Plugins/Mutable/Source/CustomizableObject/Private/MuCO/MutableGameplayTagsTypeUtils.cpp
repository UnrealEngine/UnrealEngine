// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCO/MutableGameplayTagsTypeUtils.h"


UE::Mutable::Private::FGameplayTagSet GameplayTagsUtils::MakeGameplayTagSet(const FGameplayTagContainer& Container)
{
	TArray<FName> TagNames;
	TagNames.Reserve(Container.Num());

	for (const FGameplayTag& Tag : Container)
	{
		TagNames.Add(Tag.GetTagName());
	}

	return UE::Mutable::Private::FGameplayTagSet(MoveTemp(TagNames));
}


FGameplayTagContainer GameplayTagsUtils::MakeGameplayTagContainer(const UE::Mutable::Private::FGameplayTagSet& Set)
{
	FGameplayTagContainer Container;

	for (const FName& TagName : Set.GetTagNames())
	{
		const FGameplayTag Tag = FGameplayTag::RequestGameplayTag(TagName, false);
		if (Tag.IsValid())
		{
			// Not AddTagFast, since redirects can resolve distinct names to the same tag.
			Container.AddTag(Tag);
		}
	}

	return Container;
}
