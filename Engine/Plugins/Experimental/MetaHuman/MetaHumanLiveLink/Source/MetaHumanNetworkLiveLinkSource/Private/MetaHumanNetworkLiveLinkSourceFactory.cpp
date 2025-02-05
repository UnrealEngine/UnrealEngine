// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceFactory.h"
#include "SMetaHumanNetworkLiveLinkSourceDiscoveryPanel.h"
#include "SMetaHumanNetworkLiveLinkSourceAddressPanel.h"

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
	UE_LOG(LogMetaHumanNetworkLiveLinkSource, Verbose, TEXT("Network connection string = [%s]"), *InConnectionString);

	FString Host, PortString;
	bool bSplitSuccess = InConnectionString.Split(TEXT(":"), &Host, &PortString);

	if (!bSplitSuccess)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Failed to extract host and port from connection string: '%s'"), *InConnectionString)
		return nullptr;
	}

	const bool bIsIntegerPortString = PortString.IsNumeric() && !PortString.Contains(".");
	if (!bIsIntegerPortString)
	{
		UE_LOG(LogMetaHumanNetworkLiveLinkSource, Error, TEXT("Port string '%s' contains non-integer characters."), *PortString)
		return nullptr;
	}
	
	return MakeShared<FMetaHumanNetworkLiveLinkSource>(Host, FCString::Atoi(*PortString));
}

TSharedPtr<SWidget> UMetaHumanNetworkLiveLinkSourceFactory::BuildCreationPanel(FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	return SNew(SVerticalBox)
	+ SVerticalBox::Slot()
	.FillHeight(0.8f)
	[
		SNew(SMetaHumanNetworkLiveLinkSourceDiscoveryPanel)
			.OnServerSelected(FOnMetaHumanNetworkServerSelected::CreateUObject(this, &UMetaHumanNetworkLiveLinkSourceFactory::OnCreateSourceFromServer, InOnLiveLinkSourceCreated))
	]
	+ SVerticalBox::Slot()
	.Padding(0, 5, 0, 0)
	.FillHeight(0.2f)
	[
		SNew(SMetaHumanNetworkLiveLinkSourceAddressPanel)
			.OnManuallyCreatedServer(FOnMetaHumanManuallyCreatedServer::CreateUObject(this, &UMetaHumanNetworkLiveLinkSourceFactory::OnCreateSourceFromServer, InOnLiveLinkSourceCreated))
	];		
}

void UMetaHumanNetworkLiveLinkSourceFactory::OnCreateSourceFromServer(FString InServerHost, uint16 InServerPort, FOnLiveLinkSourceCreated InOnLiveLinkSourceCreated) const
{
	const TSharedPtr<ILiveLinkSource> Source = MakeShared<FMetaHumanNetworkLiveLinkSource>(InServerHost, InServerPort);
	FString ConnectionString = FString::Format(TEXT("{0}:{1}"), { InServerHost, FString::FromInt(InServerPort) });	
	InOnLiveLinkSourceCreated.ExecuteIfBound(Source, MoveTemp(ConnectionString));
}

#undef LOCTEXT_NAMESPACE
