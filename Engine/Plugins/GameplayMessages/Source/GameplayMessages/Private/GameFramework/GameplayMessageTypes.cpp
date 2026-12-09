// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameFramework/GameplayMessageTypes.h"
#include "GameFramework/GameplayMessageRouter.h"
#include "GameplayTagsManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayMessageTypes)

//////////////////////////////////////////////////////////////////////
// FEventMessageTag

const FString FEventMessageTag::RequiredPrefix = TEXT("EventMessage");

// Helper struct to define the root tag
struct FEventGameplayTagRoot : public FGameplayTagNativeAdder
{
	FGameplayTag RootTag;

	virtual void AddTags() override
	{
		if (!RootTag.IsValid())
		{
			UGameplayTagsManager& Manager = UGameplayTagsManager::Get();
			RootTag = Manager.AddNativeGameplayTag(FName(FEventMessageTag::GetRequiredPrefix()));
		}
	}

	FORCEINLINE static FEventGameplayTagRoot& Get()
	{
		return StaticInstance;
	}

	static FEventGameplayTagRoot StaticInstance;
};
FEventGameplayTagRoot FEventGameplayTagRoot::StaticInstance;

FEventMessageTag FEventMessageTag::AddNativeTag(const FString& TagString)
{
	FString FinalString;
	FString PrefixString = FString::Printf(TEXT("%s."), *FEventMessageTag::GetRequiredPrefix());

	if (!TagString.StartsWith(PrefixString))
	{
		FinalString = PrefixString + TagString;
	}
	else
	{
		FinalString = TagString;
	}

	FGameplayTag BaseTag = UGameplayTagsManager::Get().AddNativeGameplayTag(FName(*FinalString));

	return FEventMessageTag(BaseTag);
}

FEventMessageTag FEventMessageTag::RequestGameplayTag(FName TagName, bool ErrorIfNotFound)
{
	FGameplayTag BaseTag = FGameplayTag::RequestGameplayTag(TagName, ErrorIfNotFound);
	if (BaseTag.IsValid())
	{
		return FEventMessageTag(BaseTag);
	}

	return FEventMessageTag();
}

FEventMessageTag FEventMessageTag::FromGameplayTag(FGameplayTag InTag)
{
	if (InTag.IsValid())
	{
		return FEventMessageTag(InTag);
	}

	return FEventMessageTag();
}

FEventMessageTag::FEventMessageTag(FGameplayTag InTag)
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	if (!FEventGameplayTagRoot::Get().RootTag.IsValid())
	{
		// It's possible to get here before FGameplayTagNativeAdder::AddTags() have run naturally
		FEventGameplayTagRoot::Get().AddTags();
	}	
	ensureAlwaysMsgf(InTag.MatchesTag(FEventGameplayTagRoot::Get().RootTag), TEXT("Invalid FEventMessageTag requested from FGameplayTag %s - must have root tag %s. Should you be using an FEventMessageTag rather than trying to convert an existing FGameplayTag?"), *InTag.ToString(), *FEventGameplayTagRoot::Get().RootTag.ToString());
#endif

	TagName = InTag.GetTagName();
}

FEventMessageTag UBlueprintEventMessageTagLibrary::GetEventMessageTagFromGameplayTag(FGameplayTag InTag)
{
	return FEventMessageTag::FromGameplayTag(InTag);
}

