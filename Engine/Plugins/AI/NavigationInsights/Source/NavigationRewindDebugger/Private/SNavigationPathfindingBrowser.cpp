// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNavigationPathfindingBrowser.h"

#include "Common/ProviderLock.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "NavigationEventReadModel.h"
#include "NavigationObjectResolver.h"
#include "NavigationPathfindingWidgets.h"
#include "NavigationPathfindingPresentation.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingBrowser"

namespace
{
	/**
	 * Reports no desired width, so a parent that sizes its child to the desired size still gives it the panel width.
	 * Long recorded names then clip or wrap inside their slots instead of widening the whole Rewind Details panel.
	 */
	class SNavigationBoundedWidth final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SNavigationBoundedWidth)
		{
		}
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_END_ARGS()

		void Construct(const FArguments& Arguments)
		{
			ChildSlot
			[
				Arguments._Content.Widget
			];
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(0., SCompoundWidget::ComputeDesiredSize(LayoutScaleMultiplier).Y);
		}
	};
}

void SNavigationPathfindingBrowser::Construct(const FArguments& Arguments)
{
	Model = Arguments._Model;
	if (const IRewindDebugger* Debugger = IRewindDebugger::Instance())
	{
		const TRange<double> Range = Debugger->GetCurrentViewRange();
		RangeBegin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
		RangeEnd = Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX;
	}
	TSharedRef<SWrapBox> Filters = SNew(SWrapBox).UseAllottedSize(true);
	const FText Labels[] = {LOCTEXT("AllResults", "All"), LOCTEXT("Complete", "Complete"),
		LOCTEXT("Partial", "Partial"), LOCTEXT("Failed", "Failed")};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Labels); ++Index)
	{
		const ENavigationPathfindingResultFilter Filter = static_cast<ENavigationPathfindingResultFilter>(Index);
		Filters->AddSlot().Padding(2.f)
		[
			SNew(SCheckBox).IsChecked_Lambda([this, Filter]()
			{
				return Filter == ResultFilter ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}).OnCheckStateChanged_Lambda([this, Filter](ECheckBoxState)
			{
				ResultFilter = Filter;
				RefreshRows();
			})[SNew(STextBlock).Text_Lambda([this, Filter, Label = Labels[Index]]()
			{
				return FText::Format(LOCTEXT("ResultCount", "{0} ({1})"), Label, ResultCounts[static_cast<int32>(Filter)]);
			})]
		];
	}

	ChildSlot
	[
		SNew(SNavigationBoundedWidth)
		[
		SAssignNew(Section, SExpandableArea).InitiallyCollapsed(false)
		.HeaderContent()[SNew(STextBlock).ToolTipText(LOCTEXT("Coverage", "Pathfinds are recorded wherever they happen. Polygon snapshots cover squares around players and the editor camera.")).Text_Lambda([this]()
		{
			return FText::Format(LOCTEXT("RecordedPathfinds", "Recorded pathfinds ({0} in range)"), InRangeQueries);
		})]
		.BodyContent()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(2.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
				SAssignNew(OwnerSelector, SComboBox<TSharedPtr<FNavigationPathfindingOwnerRow>>)
				.ReselectionTriggersOnSelectionChanged(true)
				.OptionsSource(&Owners).OnSelectionChanged(this, &SNavigationPathfindingBrowser::SelectOwner)
				.OnGenerateWidget(this, &SNavigationPathfindingBrowser::GenerateOwnerWidget)
				[SNew(STextBlock).Text(this, &SNavigationPathfindingBrowser::GetOwnerText).AutoWrapText(true)]
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f)
				[
					SNew(SNavigationPathfindingAction).Text(LOCTEXT("OpenRecordedObject", "Open in Rewind"))
					.IsEnabled(this, &SNavigationPathfindingBrowser::CanOpenOwner)
					.OnClicked(this, &SNavigationPathfindingBrowser::OpenOwner)
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[Filters]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).HeightOverride(180.f)
				[
					SAssignNew(QueryList, SListView<FNavigationPathfindingViewModel::FQueryPtr>)
					.ListItemsSource(&Rows).OnGenerateRow(this, &SNavigationPathfindingBrowser::GenerateRow)
					.SelectionMode(ESelectionMode::None)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(2.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SNavigationPathfindingAction).Text(LOCTEXT("ClearFilters", "Clear filters"))
					.Visibility_Lambda([this]()
					{
					return Rows.IsEmpty() && (ResultFilter != ENavigationPathfindingResultFilter::All || Model->GetPathfindingViewModel().FocusedOwner.IsSet()
						|| !Model->GetPathfindingViewModel().FocusedOwners.IsEmpty()) ?
							EVisibility::Visible : EVisibility::Collapsed;
					})
					.OnClicked_Lambda([this]()
					{
						ResultFilter = ENavigationPathfindingResultFilter::All;
						Model->GetPathfindingViewModel().FocusedOwner.Reset();
					Model->GetPathfindingViewModel().FocusedOwners.Reset();
				++Model->GetPathfindingViewModel().SelectionRevision;
						RefreshRows();
						return FReply::Handled();
					})
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
				{
					if (Rows.IsEmpty())
					{
						return InRangeQueries ? LOCTEXT("NoMatchingRecords", "No pathfinds match this owner and result filter in the visible range.") :
							LOCTEXT("NoRecordsInRange", "No pathfinds were recorded in the visible range. Change the timeline range to inspect other activity.");
					}
					return FText::Format(LOCTEXT("MatchingQueries", "{0} matching pathfinds in the visible range."), MatchingQueries);
				})
				]
			]
		]
		]
	];
	RefreshRows();
}

void SNavigationPathfindingBrowser::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const TRange<double> Range = Debugger ? Debugger->GetCurrentViewRange() : TRange<double>::All();
	const double Begin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
	const double End = Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX;
	if (View.IndexBuilds != CachedBuilds || View.SelectionRevision != CachedSelection
		|| CachedMeshId != Model->SelectedObjectId.GetMainId() || RangeBegin != Begin || RangeEnd != End)
	{
		RangeBegin = Begin;
		RangeEnd = End;
		RefreshRows();
	}
}

void SNavigationPathfindingBrowser::RefreshRows()
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	const bool bSameGeneration = Generation == Model->GetSessionGeneration();
	TMap<uint64, TSharedPtr<FNavigationPathfindingOwnerRow>> PreviousOwners;
	if (bSameGeneration)
	{
		for (const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner : Owners)
		{
			PreviousOwners.Add(Owner->OwnerId, Owner);
		}
	}
	Generation = Model->GetSessionGeneration();
	CachedBuilds = View.IndexBuilds;
	CachedSelection = View.SelectionRevision;
	CachedMeshId = Model->SelectedObjectId.GetMainId();
	FNavigationPathfindingScope Scope;
	Scope.Begin = RangeBegin;
	Scope.End = RangeEnd;
	Scope.NavmeshObjectId = CachedMeshId;

	TSet<uint64> OwnerFilter = View.FocusedOwners;
	if (View.FocusedOwner.IsSet())
	{
		OwnerFilter.Add(View.FocusedOwner.GetValue());
	}

	const bool bExternalSelectionChanged = ObservedSelectedQuery != View.SelectedQuery;
	ObservedSelectedQuery = View.SelectedQuery;
	const uint64 SelectedQueryId = ObservedSelectedQuery.QueryId != 0
		&& View.MakeKey(ObservedSelectedQuery.QueryId) == ObservedSelectedQuery
		? ObservedSelectedQuery.QueryId
		: 0;

	const uint64 PreviousTopId = !Rows.IsEmpty() ? Rows[0]->Id : 0;
	const float PreviousScrollOffset = QueryList->GetScrollOffset();
	const bool bOwnersMatch = OwnerFilter.Num() == CachedRowsOwnerIds.Num()
		&& OwnerFilter.Includes(CachedRowsOwnerIds);
	const bool bScopeUnchanged = bSameGeneration
		&& View.GetIndexEpoch() == CachedRowsIndexEpoch
		&& CachedMeshId == CachedRowsMeshId
		&& ResultFilter == CachedRowsResultFilter
		&& RangeBegin == CachedRowsRangeBegin
		&& RangeEnd == CachedRowsRangeEnd
		&& bOwnersMatch;

	int32 PrependedCount = 0;
	if (bScopeUnchanged)
	{
		// Incremental tail scan: only touch newly appended queries in [CachedScannedEnd, NewEnd).
		FNavigationPathfindingViewModel::FBrowserSummary Delta;
		const int32 NewScannedEnd = View.SummarizeBrowserScopeDelta(Scope, OwnerFilter, ResultFilter, CachedScannedEnd, Delta);
		CachedScannedEnd = NewScannedEnd;
		InRangeQueries += Delta.InRangeCount;
		MatchingQueries += Delta.MatchingCount;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(ResultCounts); ++Index)
		{
			ResultCounts[Index] += Delta.ResultCounts[Index];
		}
		for (const TPair<uint64, int32>& Pair : Delta.OwnerCounts)
		{
			CachedOwnerCounts.FindOrAdd(Pair.Key) += Pair.Value;
		}
		for (const TPair<uint64, FNavigationPathfindingViewModel::FQueryPtr>& Latest : Delta.LatestQueryByOwner)
		{
			const UE::Navigation::FPathfindingRecord& Query = *Latest.Value;
			OwnerFocusTargets.Add(Latest.Key, FNavigationFocusTarget{Query.RecordingTime,
				FNavigationPathfindingViewModel::GetFocusBounds(Query), View.ResolveWorld(Query)});
		}
		LastRefreshTouchedRows = Delta.MatchingQueries.Num();
		if (!Delta.MatchingQueries.IsEmpty())
		{
			PrependedCount = Delta.MatchingQueries.Num();
			Rows.Insert(Delta.MatchingQueries, 0);
		}
	}
	else
	{
		// Single binary-searched pass over [Begin, End] with no intermediate query copies.
		FNavigationPathfindingViewModel::FBrowserSummary Summary;
		View.SummarizeBrowserScope(Scope, OwnerFilter, ResultFilter, Summary);

		CachedScannedEnd = Summary.EndIndex;
		InRangeQueries = Summary.InRangeCount;
		MatchingQueries = Summary.MatchingCount;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(ResultCounts); ++Index)
		{
			ResultCounts[Index] = Summary.ResultCounts[Index];
		}
		CachedOwnerCounts = MoveTemp(Summary.OwnerCounts);
		OwnerFocusTargets.Reset();
		for (const TPair<uint64, FNavigationPathfindingViewModel::FQueryPtr>& Latest : Summary.LatestQueryByOwner)
		{
			const UE::Navigation::FPathfindingRecord& Query = *Latest.Value;
			OwnerFocusTargets.Add(Latest.Key, FNavigationFocusTarget{Query.RecordingTime,
				FNavigationPathfindingViewModel::GetFocusBounds(Query), View.ResolveWorld(Query)});
		}
		if (PreviousTopId != 0)
		{
			for (int32 Index = 0; Index < Summary.MatchingQueries.Num(); ++Index)
			{
				if (Summary.MatchingQueries[Index]->Id == PreviousTopId)
				{
					PrependedCount = Index;
					break;
				}
			}
		}
		LastRefreshTouchedRows = Summary.MatchingQueries.Num();
		Rows = MoveTemp(Summary.MatchingQueries);
	}

	Owners.Reset();
	for (const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner : View.Owners)
	{
		const int32* const Count = CachedOwnerCounts.Find(Owner->OwnerId);
		if (!Count)
		{
			continue;
		}

		const TSharedPtr<FNavigationPathfindingOwnerRow>* const Existing = PreviousOwners.Find(Owner->OwnerId);
		TSharedPtr<FNavigationPathfindingOwnerRow> Retained = Existing ? *Existing : MakeShared<FNavigationPathfindingOwnerRow>();
		*Retained = *Owner;
		Retained->QueryCount = *Count;
		Owners.Add(MoveTemp(Retained));
	}
	const TSharedPtr<FNavigationPathfindingOwnerRow>* const PreviousAll = PreviousOwners.Find(MAX_uint64);
	TSharedRef<FNavigationPathfindingOwnerRow> All = PreviousAll ? PreviousAll->ToSharedRef() : MakeShared<FNavigationPathfindingOwnerRow>();
	All->QueryCount = 0;
	All->OwnerId = MAX_uint64;
	All->Label = LOCTEXT("AllOwners", "All recorded entities");
	for (const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner : Owners)
	{
		All->QueryCount += Owner->QueryCount;
	}
	Owners.Insert(All, 0);
	OwnerSelector->RefreshOptions();
	const uint64 SelectedOwner = View.FocusedOwner.Get(MAX_uint64);
	const TSharedPtr<FNavigationPathfindingOwnerRow>* const Selected = Owners.FindByPredicate(
		[SelectedOwner](const TSharedPtr<FNavigationPathfindingOwnerRow>& Owner)
		{
			return Owner->OwnerId == SelectedOwner;
		});
	if (!OwnerSelector->IsOpen())
	{
		OwnerSelector->SetSelectedItem(Selected ? *Selected : TSharedPtr<FNavigationPathfindingOwnerRow>());
	}

	FNavigationPathfindingViewModel::FQueryPtr RowToScroll;
	if (bExternalSelectionChanged && SelectedQueryId != 0)
	{
		RowToScroll = View.FindQuery(ObservedSelectedQuery);
	}

	CachedRowsIndexEpoch = View.GetIndexEpoch();
	CachedRowsMeshId = CachedMeshId;
	CachedRowsResultFilter = ResultFilter;
	CachedRowsRangeBegin = RangeBegin;
	CachedRowsRangeEnd = RangeEnd;
	CachedRowsOwnerIds = MoveTemp(OwnerFilter);

	++RowBuilds;
	QueryList->RequestListRefresh();
	if (RowToScroll)
	{
		QueryList->RequestScrollIntoView(RowToScroll);
	}
	else if (bSameGeneration && PrependedCount > 0 && PreviousScrollOffset > 0.f)
	{
		// Keep the scrolled viewport anchored to the same older rows when live pathfinds prepend at the top.
		QueryList->SetScrollOffset(PreviousScrollOffset + static_cast<float>(PrependedCount));
	}
}

void SNavigationPathfindingBrowser::OnQuerySelectedFromList(FNavigationPathfindingQueryKey Key)
{
	ObservedSelectedQuery = Key;
}

TSharedRef<SWidget> SNavigationPathfindingBrowser::GenerateOwnerWidget(TSharedPtr<FNavigationPathfindingOwnerRow> Owner)
{
	const TWeakPtr<SNavigationPathfindingBrowser> WeakBrowser = SharedThis(this);
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[SNew(STextBlock).Text_Lambda([Owner]()
			{
				return FText::Format(LOCTEXT("OwnerCount", "{0} ({1})"), Owner->Label, Owner->QueryCount);
			})
			.ToolTipText_Lambda([Owner]() { return Owner->Kind; }).AutoWrapText(true)]
		+ SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SNavigationPathfindingAction).Text(LOCTEXT("OwnerFocus", "Focus"))
			.IsEnabled_Lambda([WeakBrowser, OwnerId = Owner->OwnerId]()
			{
				const TSharedPtr<SNavigationPathfindingBrowser> Browser = WeakBrowser.Pin();
				return Browser && Browser->GetOwnerFocusTarget(OwnerId).Bounds.IsValid;
			})
			.OnClicked_Lambda([WeakBrowser, OwnerId = Owner->OwnerId]()
			{
				const TSharedPtr<SNavigationPathfindingBrowser> Browser = WeakBrowser.Pin();
				if (Browser)
				{
					const FNavigationFocusTarget Target = Browser->GetOwnerFocusTarget(OwnerId);
					if (Target.Time.IsSet() && Target.Bounds.IsValid)
					{
						FNavigationObjectResolver::Focus(Target.Time.GetValue(), Target.Bounds, Target.WorldId);
					}
				}

				return FReply::Handled();
			})
		];
}

FNavigationFocusTarget SNavigationPathfindingBrowser::GetOwnerFocusTarget(uint64 OwnerId) const
{
	if (Generation != Model->GetSessionGeneration())
	{
		return {};
	}

	return OwnerFocusTargets.FindRef(OwnerId);
}

void SNavigationPathfindingBrowser::SelectOwner(TSharedPtr<FNavigationPathfindingOwnerRow> Owner, ESelectInfo::Type SelectInfo)
{
	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	if (Owner && (View.FocusedOwner.Get(MAX_uint64) != Owner->OwnerId
		|| (SelectInfo != ESelectInfo::Direct && !View.FocusedOwners.IsEmpty())))
	{
		View.FocusOwner(Generation, Owner->OwnerId == MAX_uint64 ? TOptional<uint64>() : Owner->OwnerId);
		RefreshRows();
	}
}

FText SNavigationPathfindingBrowser::GetOwnerText() const
{
	const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	if (!View.FocusedOwner.IsSet() && !View.FocusedOwners.IsEmpty())
	{
		return LOCTEXT("AssociatedOwners", "Associated recorded entities");
	}
	return View.FocusedOwner.IsSet() ? View.GetOwnerLabel(View.FocusedOwner.GetValue()) : LOCTEXT("AllOwners", "All recorded entities");
}

TSharedRef<ITableRow> SNavigationPathfindingBrowser::GenerateRow(FNavigationPathfindingViewModel::FQueryPtr QueryPtr,
	const TSharedRef<STableViewBase>& Owner)
{
	const FNavigationPathfindingQueryKey Key = Model->GetPathfindingViewModel().MakeKey(QueryPtr->Id);
	const FSimpleDelegate OnSelected = FSimpleDelegate::CreateSP(this, &SNavigationPathfindingBrowser::OnQuerySelectedFromList, Key);
	return SNew(STableRow<FNavigationPathfindingViewModel::FQueryPtr>, Owner)
	[
		SNew(SNavigationPathfindingPreviewRow).Model(Model).Target(FNavigationPathfindingTarget{Key})
		.OnSelected(OnSelected)
		[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(2.f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text_Lambda([this, QueryPtr]()
				{
					const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
					const UE::Navigation::FPathfindingRecord& Query = *QueryPtr;
					return FText::Format(LOCTEXT("QueryRow", "Pathfind #{0}  {1}"),
						View.GetIdText(Query.Id), View.GetOwnerLabel(Query.OwnerId, View.ResolveWorld(Query)));
				})
				.ToolTipText_Lambda([this, QueryPtr]()
				{
					return Model->GetPathfindingViewModel().GetIdentityToolTip(*QueryPtr);
				})
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Text_Lambda([this, QueryPtr]()
				{
					const UE::Navigation::FPathfindingRecord& Query = *QueryPtr;
					const FText Duration = Query.Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt ?
						LOCTEXT("NoSolve", "No solve") : UE::Navigation::Rewind::GetPathfindingDurationText(Query.DurationSeconds);
					const FText Cause = Model->GetPathfindingViewModel().GetFailureText(Query);
					const FText Detail = !Cause.IsEmpty() ? Cause : Query.bPartial && Query.HasPoints() ?
						FText::Format(LOCTEXT("ResultGap", "gap {0}"), UE::Navigation::Rewind::GetPathfindingLengthText(
							FVector::Distance(Query.GetLastPointLocation(), Query.End))) : FText::GetEmpty();
					return FText::Format(Detail.IsEmpty() ? LOCTEXT("PathfindResult", "{0} - {1} - {2} s") :
						LOCTEXT("PathfindResultCause", "{0} - {1} - {2} s - {3}"),
						Model->GetPathfindingViewModel().GetResultText(Query), Duration, FText::AsNumber(Query.RecordingTime), Detail);
				}).AutoWrapText(true)
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top)
		[UE::Navigation::Rewind::MakeQueryFocus(Model.ToSharedRef(), Key, OnSelected)]
		]
	];
}

bool SNavigationPathfindingBrowser::CanOpenOwner() const
{
	return CanOpenOwnerObject(*Model, Model->GetPathfindingViewModel().FocusedOwner, Generation);
}

bool SNavigationPathfindingBrowser::CanOpenOwnerObject(FNavigationEventReadModel& Model, TOptional<uint64> OwnerId,
	uint64 Generation)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const UE::Navigation::FPathfindingIdentity* const Identity = OwnerId.IsSet() ? Model.PathfindingIdentities.Find(OwnerId.GetValue()) : nullptr;
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
	if (!Identity || !Identity->ObjectId || !Session || !Model.IsSessionCurrent(Session, Generation))
	{
		return false;
	}

	const IGameplayProvider* Provider = nullptr;
	{
		TraceServices::FAnalysisSessionReadScope SessionRead(*Session);
		Provider = Session->ReadProvider<IGameplayProvider>("GameplayProvider");
	}
	if (!Provider)
	{
		return false;
	}

	TraceServices::FProviderReadScopeLock ReadScope(*Provider);
	return Provider->FindObjectInfo(Identity->ObjectId) != nullptr;
}

bool SNavigationPathfindingBrowser::OpenOwnerObject(FNavigationEventReadModel& Model, uint64 OwnerId, uint64 Generation)
{
	if (!CanOpenOwnerObject(Model, OwnerId, Generation))
	{
		return false;
	}

	const UE::Navigation::FPathfindingIdentity* const Identity = Model.PathfindingIdentities.Find(OwnerId);
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const RewindDebugger::FObjectId ObjectId(Identity->ObjectId);
	Debugger->SetObjectToDebug(ObjectId);
	Debugger->SelectTrack(ObjectId);
	Model.GetPathfindingViewModel().FocusOwner(Generation, OwnerId);
	return true;
}

FReply SNavigationPathfindingBrowser::OpenOwner()
{
	const TOptional<uint64> Owner = Model->GetPathfindingViewModel().FocusedOwner;
	if (Owner.IsSet())
	{
		OpenOwnerObject(*Model, Owner.GetValue(), Generation);
	}

	return FReply::Handled();
}

void SNavigationPathfindingBrowser::CollectDiagnostics(TArray<FString>& OutLines) const
{
	OutLines.Add(FString::Printf(TEXT("NavigationPathfindBrowser parent=Rewind.Details generation=%llu owners=%d shown=%d total=%d row_builds=%d open_object=%d"),
		Generation, Owners.Num(), Rows.Num(), MatchingQueries, RowBuilds, CanOpenOwner()));
}

#undef LOCTEXT_NAMESPACE
