// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Misc/App.h"
#include "MetaHumanNetworkDiscovery.h"
#include "Brushes/SlateColorBrush.h"

#include "Widgets/Input/SEditableTextBox.h"

namespace ESelectInfo { enum Type : int; }
template <typename ItemType> class SListView;

class ITableRow;
class STableViewBase;

using FDiscoveryResultPtr = TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer, ESPMode::ThreadSafe>;

DECLARE_DELEGATE_TwoParams(FOnMetaHumanNetworkServerSelected, FString Address, uint16 Port);

class SMetaHumanNetworkLiveLinkSourceDiscoveryPanel : public SCompoundWidget
{
	SLATE_BEGIN_ARGS(SMetaHumanNetworkLiveLinkSourceDiscoveryPanel) {}
		SLATE_EVENT(FOnMetaHumanNetworkServerSelected, OnServerSingleClicked)
		SLATE_EVENT(FOnMetaHumanNetworkServerSelected, OnServerDoubleClicked)
	SLATE_END_ARGS()

	SMetaHumanNetworkLiveLinkSourceDiscoveryPanel();

	void Construct(const FArguments& Args);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	static constexpr int DiscoveryPeriod = 10;
	static constexpr int DelayToRefreshAfterDiscovery = 2;
	
	/** The last time at which discovery request was sent. */
	double LastDiscoveryRequest = 0;
	
	bool bShouldRefreshUI = true;
	bool bDelayedRefreshUIAfterDiscovery = false;

	FSlateColorBrush DiscoveryListBorderBrush;
	
	/** The widgets displayed in the list. */
	TSharedPtr<SListView<TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>>> ListView;

	/** The servers displayed by the list. */
	TArray<TSharedPtr<FMetaHumanNetworkDiscovery::FDiscoveredServer>> Servers;

	/** A server in the list was single-clicked. */
	FOnMetaHumanNetworkServerSelected OnServerSingleClicked;

	/** A server in the list was double-clicked. */
	FOnMetaHumanNetworkServerSelected OnServerDoubleClicked;
	
	TSharedPtr<FMetaHumanNetworkDiscovery> Discovery;
};
