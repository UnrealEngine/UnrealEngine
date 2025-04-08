// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanNetworkLiveLinkSourceDiscoveryPanel.h"

#include "MetaHumanNetworkLiveLinkSourceEditorModule.h"

#include "DetailLayoutBuilder.h"

#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceDiscoveryPanel"

namespace ServerPollUI
{
	const FName ServerName(TEXT("Name"));
	const FName ServerAddress(TEXT("Address"));
	const FName ServerPort(TEXT("Port"));
};

namespace
{
	bool operator==(const FMetaHumanNetworkDiscovery::FDiscoveredServer& InLHS, const FMetaHumanNetworkDiscovery::FDiscoveredServer& InRHS)
	{
		return InLHS.Id == InRHS.Id;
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
			.Padding(FMargin(4.0f, 4.0f)),
			OwnerTableView
		);
	}

	/** Overridden from SMultiColumnTableRow.  Generates a widget for this column of the list view. */
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		if (ColumnName == ServerPollUI::ServerName)
		{
			return SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromString(PollResultPtr->Name));
		}
		else if (ColumnName == ServerPollUI::ServerAddress)
		{
			return SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromString(PollResultPtr->Ip));
		}
		else if (ColumnName == ServerPollUI::ServerPort)
		{
			return SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromString(FString::FromInt(PollResultPtr->ControlPort)));
		}

		return SNullWidget::NullWidget;
	}

private:
	FDiscoveryResultPtr PollResultPtr;
};

SMetaHumanNetworkLiveLinkSourceDiscoveryPanel::SMetaHumanNetworkLiveLinkSourceDiscoveryPanel()
: DiscoveryListBorderBrush(FSlateColorBrush(FSlateColor::UseForeground()))
{
	FMetaHumanNetworkLiveLinkSourceEditorModule& Module = FModuleManager::LoadModuleChecked<FMetaHumanNetworkLiveLinkSourceEditorModule>(TEXT("MetaHumanNetworkLiveLinkSourceEditor"));
	Discovery = Module.GetDiscovery();
}

void SMetaHumanNetworkLiveLinkSourceDiscoveryPanel::Construct(const FArguments& Args)
{
	OnServerSingleClicked = Args._OnServerSingleClicked;
	OnServerDoubleClicked = Args._OnServerDoubleClicked;

	Discovery->SetNotificationHandler(
		FMetaHumanNetworkDiscovery::FOnMetaHumanNetworkDiscoveryEvent::CreateLambda([this](FMetaHumanNetworkDiscovery::DiscoveryEventType EventType, FMetaHumanNetworkDiscovery::FDiscoveredServer Server)
		{
			bShouldRefreshUI = true;
		})
	);

	ChildSlot
	[
		SNew(SBox)
		.Padding(0.0f, 0.0f, 0.0f, 8.0f)
		.MinDesiredHeight(58.0f)
		.MaxDesiredHeight(140.0f)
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
					OnServerSingleClicked.ExecuteIfBound(Server->Ip, Server->ControlPort);
				}
			})
			.OnMouseButtonDoubleClick_Lambda([this](TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer> Server)
			{
				if (Server)
				{
					OnServerDoubleClicked.ExecuteIfBound(Server->Ip, Server->ControlPort);
				}
			})
			.HeaderRow
			(
				SNew(SHeaderRow)
				+ SHeaderRow::Column(ServerPollUI::ServerName)
				.DefaultLabel(LOCTEXT("ServerName", "Name"))
				.HeaderContentPadding(FMargin(6.0f))
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("ServerName", "Name"))
				]
				+ SHeaderRow::Column(ServerPollUI::ServerAddress)
				.DefaultLabel(LOCTEXT("ServerAddress", "Address"))
				.HeaderContentPadding(FMargin(6.0f))
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("ServerAddress", "Address"))
				]
				+ SHeaderRow::Column(ServerPollUI::ServerPort)
				.DefaultLabel(LOCTEXT("ServerPort", "Port"))
				.HeaderContentPadding(FMargin(6.0f))
				[
					SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(LOCTEXT("ServerPort", "Port"))
				]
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

		// Sort the servers in the list by device name then id for consistent ordering
		Servers.Sort([](const TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>& Server1, const TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>& Server2)
		{
			if (Server1->Name == Server2->Name)
			{
				return Server1->Id < Server2->Id;
			}
			else
			{
				return Server1->Name < Server2->Name;
			}
		});

		ListView->RequestListRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
