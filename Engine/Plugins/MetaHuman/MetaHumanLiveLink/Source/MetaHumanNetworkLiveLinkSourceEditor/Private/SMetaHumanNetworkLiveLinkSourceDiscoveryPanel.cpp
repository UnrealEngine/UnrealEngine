// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanNetworkLiveLinkSourceDiscoveryPanel.h"

#include "MetaHumanNetworkLiveLinkSourceEditorModule.h"

#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceFactory"

namespace ServerPollUI
{
	const FName ServerName(TEXT("Name"));
	const FName ServerIp(TEXT("Ip"));
	const FName ServerPort(TEXT("Port"));
};

namespace
{
	bool operator==(const FMetaHumanNetworkDiscovery::FDiscoveredServer& InLHS, const FMetaHumanNetworkDiscovery::FDiscoveredServer& InRHS)
	{
		return InLHS.Id== InRHS.Id;
	}
}

class SProviderPollRow : public SMultiColumnTableRow<FDiscoveryResultPtr>
{
public:
	SLATE_BEGIN_ARGS(SProviderPollRow) {}

		/** The list item for this row */
		SLATE_ARGUMENT(FDiscoveryResultPtr, PollResultPtr)

	SLATE_END_ARGS()

	void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& OwnerTableView)
	{
		PollResultPtr = Args._PollResultPtr;

		SMultiColumnTableRow<FDiscoveryResultPtr>::Construct(
			FSuperRowType::FArguments()
			.Padding(1.0f),
			OwnerTableView
		);
	}

	/** Overridden from SMultiColumnTableRow.  Generates a widget for this column of the list view. */
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		if (ColumnName == ServerPollUI::ServerName)
		{
			return SNew(STextBlock)
				.Text(FText::FromString(PollResultPtr->Name));
		}
		else if (ColumnName == ServerPollUI::ServerIp)
		{
			return SNew(STextBlock)
				.Text(FText::FromString(PollResultPtr->Ip));
		}
		else if (ColumnName == ServerPollUI::ServerPort)
		{
			return SNew(STextBlock)
				.Text(FText::FromString(FString::FromInt(PollResultPtr->ControlPort)));
		}

		return SNullWidget::NullWidget;
	}

private:
	FDiscoveryResultPtr PollResultPtr;
};

SMetaHumanNetworkLiveLinkSourceDiscoveryPanel::SMetaHumanNetworkLiveLinkSourceDiscoveryPanel() {
	FMetaHumanNetworkLiveLinkSourceEditorModule& Module = FModuleManager::LoadModuleChecked<FMetaHumanNetworkLiveLinkSourceEditorModule>(TEXT("MetaHumanNetworkLiveLinkSourceEditor"));

	Discovery = Module.GetDiscovery();
}

void SMetaHumanNetworkLiveLinkSourceDiscoveryPanel::Construct(const FArguments& Args)
{
	OnServerSelected = Args._OnServerSelected;

	Discovery->SetNotificationHandler(
		FMetaHumanNetworkDiscovery::FOnMetaHumanNetworkDiscoveryEvent::CreateLambda([this](FMetaHumanNetworkDiscovery::DiscoveryEventType EventType, FMetaHumanNetworkDiscovery::FDiscoveredServer Server)
		{
			bShouldRefreshUI = true;
		})
	);

	ChildSlot
	[
		SNew(SBox)
		.HeightOverride(200)
		.WidthOverride(400)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>>)
			.ListItemsSource(&Servers)
			.SelectionMode(ESelectionMode::SingleToggle)
			.OnGenerateRow_Lambda([](const TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>& Server, const TSharedRef<STableViewBase>& OwnerTable)
			{
				return SNew(SProviderPollRow, OwnerTable).PollResultPtr(Server);
			})
			.OnSelectionChanged_Lambda([this](TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer> Server, ESelectInfo::Type SelectionType)
			{
				if (Server)
				{
					OnServerSelected.ExecuteIfBound(Server->Ip, Server->ControlPort);
				}
			})
			.HeaderRow
			(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(ServerPollUI::ServerName)
				.DefaultLabel(LOCTEXT("MetaHumanNetworkDiscoveryServerName", "Name"))
				.FillWidth(5.0f)
				+ SHeaderRow::Column(ServerPollUI::ServerIp)
				.DefaultLabel(LOCTEXT("MetaHumanNetworkDiscoveryServerHost", "Host"))
				.FillWidth(3.5f)
				+ SHeaderRow::Column(ServerPollUI::ServerPort)
				.DefaultLabel(LOCTEXT("MetaHumanNetworkDiscoveryServerPort", "Port"))
				.FillWidth(1.5f)
			)
		]
	];
}

void SMetaHumanNetworkLiveLinkSourceDiscoveryPanel::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	if (InCurrentTime - LastDiscoveryRequest > DiscoveryPeriod)
	{
		Discovery->SendDiscoveryRequest();
		LastDiscoveryRequest = InCurrentTime;
		bDelayedRefreshUIAfterDiscovery = true;
	}

	// This causes UI to NOT refresh discovered list immediately when discovery request is sent, which
	// improves list behavior. List will not stay empty for a brief period between discovery request
	// being sent and first response being received.
	// This also takes care of emptying the list if all devices went offline.
	if (bDelayedRefreshUIAfterDiscovery && InCurrentTime - LastDiscoveryRequest > DelayToRefreshAfterDiscovery) {
		bDelayedRefreshUIAfterDiscovery = false;
		bShouldRefreshUI = true;
	}

	if (bShouldRefreshUI)
	{
		// Disable delayed refresh, since we may be refreshing before timeout
		// This prevent unnecessary refresh.
		bDelayedRefreshUIAfterDiscovery = false;

		bShouldRefreshUI = false;

		Servers.Empty();

		TArray<FMetaHumanNetworkDiscovery::FDiscoveredServer> DiscoveredServers = Discovery->GetDiscoveredServers();
		for (const FMetaHumanNetworkDiscovery::FDiscoveredServer& Server : DiscoveredServers)
		{
			Servers.Add(MakeShared<FMetaHumanNetworkDiscovery::FDiscoveredServer>(Server));
		}

		ListView->RequestListRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
