// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"

#include "NavigationObjectResolver.h"
#include "NavigationPathfindingViewModel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FNavigationEventReadModel;
class SExpandableArea;
template <typename OptionType> class SComboBox;

/** Recorded-owner browsing does not depend on live objects or object-channel track discovery. */
class SNavigationPathfindingBrowser : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationPathfindingBrowser)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
	void CollectDiagnostics(TArray<FString>& OutLines) const;
	/** True when the requester's object is in the open trace, so it can be selected in the Rewind Debugger. */
	static bool CanOpenOwnerObject(FNavigationEventReadModel& Model, TOptional<uint64> OwnerId, uint64 Generation);
	/** Selects the requester's object and track in the Rewind Debugger and filters the recorded pathfinds to it. */
	static bool OpenOwnerObject(FNavigationEventReadModel& Model, uint64 OwnerId, uint64 Generation);

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNavigationPathfindingBrowserRangeTest;
	friend class FNavigationPathfindingBrowserLargeRangeTest;
	friend class FNavigationPathfindingBrowserFitTest;
	friend class FNavigationPathfindingWidgetTest;
	friend class FNavigationPathfindingConnectionsTest;
	friend class FNavigationPathfindingClickPathCommand;
#endif
	void RefreshRows();
	void OnQuerySelectedFromList(FNavigationPathfindingQueryKey Key);
	TSharedRef<SWidget> GenerateOwnerWidget(TSharedPtr<FNavigationPathfindingOwnerRow> Owner);
	FNavigationFocusTarget GetOwnerFocusTarget(uint64 OwnerId) const;
	TSharedRef<ITableRow> GenerateRow(FNavigationPathfindingViewModel::FQueryPtr Query, const TSharedRef<STableViewBase>& Owner);
	void SelectOwner(TSharedPtr<FNavigationPathfindingOwnerRow> Owner, ESelectInfo::Type SelectInfo);
	FText GetOwnerText() const;
	bool CanOpenOwner() const;
	FReply OpenOwner();
	TSharedPtr<FNavigationEventReadModel> Model;
	TArray<TSharedPtr<FNavigationPathfindingOwnerRow>> Owners;
	TMap<uint64, FNavigationFocusTarget> OwnerFocusTargets;
	TArray<FNavigationPathfindingViewModel::FQueryPtr> Rows;
	TSharedPtr<SComboBox<TSharedPtr<FNavigationPathfindingOwnerRow>>> OwnerSelector;
	TSharedPtr<SListView<FNavigationPathfindingViewModel::FQueryPtr>> QueryList;
	TSharedPtr<SExpandableArea> Section;
	ENavigationPathfindingResultFilter ResultFilter = ENavigationPathfindingResultFilter::All;
	uint64 CachedBuilds = MAX_uint64;
	uint64 CachedSelection = MAX_uint64;
	FNavigationPathfindingQueryKey ObservedSelectedQuery;
	/** The navmesh whose pathfinds the rows list; zero lists every recorded pathfind. */
	uint64 CachedMeshId = MAX_uint64;
	uint64 Generation = MAX_uint64;
	int32 MatchingQueries = 0;
	int32 InRangeQueries = 0;
	int32 ResultCounts[4] = {};
	double RangeBegin = -DBL_MAX;
	double RangeEnd = DBL_MAX;
	/** Scope and index state cached for the current Rows array so live refreshes prepend only new queries. */
	ENavigationPathfindingResultFilter CachedRowsResultFilter = ENavigationPathfindingResultFilter::All;
	uint64 CachedRowsMeshId = MAX_uint64;
	uint64 CachedRowsIndexEpoch = MAX_uint64;
	double CachedRowsRangeBegin = -DBL_MAX;
	double CachedRowsRangeEnd = DBL_MAX;
	TSet<uint64> CachedRowsOwnerIds;
	TMap<uint64, int32> CachedOwnerCounts;
	int32 CachedScannedEnd = 0;
	int32 LastRefreshTouchedRows = 0;
	int32 RowBuilds = 0;
};
