// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceFactory.h"

#include "MetaHumanNetworkLiveLinkSource.h"

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceFactory"

DEFINE_LOG_CATEGORY(LogMetaHumanNetworkLiveLinkSourceFactory);

FText UMetaHumanNetworkLiveLinkSourceFactory::GetSourceDisplayName() const
{
	return LOCTEXT("SourceDisplayName", "MetaHuman (Network)");
}

FText UMetaHumanNetworkLiveLinkSourceFactory::GetSourceTooltip() const
{
	return LOCTEXT("SourceTooltip", "MetaHuman facial animation from a network device.");
}

TSharedPtr<ILiveLinkSource> UMetaHumanNetworkLiveLinkSourceFactory::CreateSource(const FString& InConnectionString) const
{
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Creating source using connection string '%s'"), *InConnectionString);
	return MakeShared<FMetaHumanNetworkLiveLinkSource>(InConnectionString);
}

#undef LOCTEXT_NAMESPACE
