// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioExample1Factory.h"
#include "AudioExample1Source.h"

#define LOCTEXT_NAMESPACE "AudioExample1"



FText UAudioExample1Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Audio Example 1");
}

FText UAudioExample1Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Audio Example 1 tooltip");
}

ULiveLinkSourceFactory::EMenuType UAudioExample1Factory::GetMenuType() const
{
	return EMenuType::MenuEntry;
}

TSharedPtr<ILiveLinkSource> UAudioExample1Factory::CreateSource(const FString& InConnectionString) const
{
	// Create a Live Link source of the specific type.
	// FAudioExample1Source inherits from FMetaHumanLocalLiveLinkSource which
	// in turn inherits from ILiveLinkSource.

	return MakeShared<FAudioExample1Source>();
}

#undef LOCTEXT_NAMESPACE
