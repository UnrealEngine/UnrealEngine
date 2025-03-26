// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample1Factory.h"
#include "VideoExample1Source.h"

#define LOCTEXT_NAMESPACE "VideoExample1"



FText UVideoExample1Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Video Example 1");
}

FText UVideoExample1Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Video Example 1 tooltip");
}

ULiveLinkSourceFactory::EMenuType UVideoExample1Factory::GetMenuType() const
{
	return EMenuType::MenuEntry;
}

TSharedPtr<ILiveLinkSource> UVideoExample1Factory::CreateSource(const FString& InConnectionString) const
{
	// Create a Live Link source of the specific type.
	// FVideoExample1Source inherits from FMetaHumanLocalLiveLinkSource which
	// in turn inherits from ILiveLinkSource.

	return MakeShared<FVideoExample1Source>();
}

#undef LOCTEXT_NAMESPACE
