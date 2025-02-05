// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample3Factory.h"
#include "VideoExample3Source.h"

#define LOCTEXT_NAMESPACE "VideoExample3"



FText UVideoExample3Factory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "Video Example 3");
}

FText UVideoExample3Factory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "Video Example 3 tooltip");
}

ULiveLinkSourceFactory::EMenuType UVideoExample3Factory::GetMenuType() const
{
	return EMenuType::MenuEntry;
}

TSharedPtr<ILiveLinkSource> UVideoExample3Factory::CreateSource(const FString& InConnectionString) const
{
	return MakeShared<FVideoExample3Source>();
}

#undef LOCTEXT_NAMESPACE
