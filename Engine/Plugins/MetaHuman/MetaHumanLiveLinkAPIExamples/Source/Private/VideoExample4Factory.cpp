// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample4Factory.h"
#include "VideoExample4Source.h"

#define LOCTEXT_NAMESPACE "VideoExample4"



FText UVideoExample4Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Video Example 4");
}

FText UVideoExample4Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Video Example 4 tooltip");
}

ULiveLinkSourceFactory::EMenuType UVideoExample4Factory::GetMenuType() const
{
	return EMenuType::MenuEntry;
}

TSharedPtr<ILiveLinkSource> UVideoExample4Factory::CreateSource(const FString& InConnectionString) const
{
	return MakeShared<FVideoExample4Source>();
}

#undef LOCTEXT_NAMESPACE
