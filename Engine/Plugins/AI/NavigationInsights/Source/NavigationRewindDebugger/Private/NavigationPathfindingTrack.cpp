// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPathfindingTrack.h"
#include "NavigationPathfindingPresentation.h"

#include "AI/Navigation/NavigationTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IRewindDebugger.h"
#include "Input/Events.h"
#include "Layout/WidgetPath.h"
#include "InputCoreTypes.h"
#include "NavigationEventReadModel.h"
#include "Rendering/DrawElements.h"
#include "SNavigationDetails.h"
#include "SSimpleTimeSlider.h"
#include "Styling/AppStyle.h"
#include "Widgets/SLeafWidget.h"

#define LOCTEXT_NAMESPACE "NavigationPathfindingTrack"

class SNavigationPathfindingTimeline : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationPathfindingTimeline)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(uint64, MeshId)
		SLATE_ARGUMENT(uint64, OwnerId)
		SLATE_ARGUMENT(uint64, Generation)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments)
	{
		Model = Arguments._Model;
		MeshId = Arguments._MeshId;
		OwnerId = Arguments._OwnerId;
		Generation = Arguments._Generation;
		SetClipping(EWidgetClipping::ClipToBounds);
		const TSharedRef<FSimpleTimeSliderInputMetaData> Metadata = MakeShared<FSimpleTimeSliderInputMetaData>();
		Metadata->OnMouseButtonDown = FSimpleTimeSliderInputMetaData::FOnMouseButtonDown::CreateSP(
			this, &SNavigationPathfindingTimeline::OnMouseButtonDown);
		AddMetadata(Metadata);
	}
	virtual ~SNavigationPathfindingTimeline() override
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		View.ClearFocusedPreview(PreviewTarget, this);
		View.ClearPreview(PreviewTarget, this);
	}
	virtual bool SupportsKeyboardFocus() const override
	{
		return true;
	}
	virtual FReply OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event) override
	{
		bFocused = true;
		PreviewBar(Bars.IsValidIndex(PreviewIndex) ? PreviewIndex : 0);
		return FReply::Handled();
	}
	virtual void OnFocusLost(const FFocusEvent& Event) override
	{
		SLeafWidget::OnFocusLost(Event);
		bFocused = false;
		Model->GetPathfindingViewModel().ClearFocusedPreview(PreviewTarget, this);
		if (!IsHovered())
		{
			Model->GetPathfindingViewModel().ClearPreview(PreviewTarget, this);
		}
	}
	virtual void OnMouseLeave(const FPointerEvent& Event) override
	{
		SLeafWidget::OnMouseLeave(Event);
		if (!HasKeyboardFocus())
		{
			Model->GetPathfindingViewModel().ClearPreview(PreviewTarget, this);
		}
	}
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		if (!Bars.IsEmpty() && (Event.GetKey() == EKeys::Left || Event.GetKey() == EKeys::Right))
		{
			PreviewBar(FMath::Clamp(PreviewIndex + (Event.GetKey() == EKeys::Right ? 1 : -1), 0, Bars.Num() - 1));
			return FReply::Handled();
		}

		if (Event.GetKey() == EKeys::Enter && Bars.IsValidIndex(PreviewIndex))
		{
			Model->GetPathfindingViewModel().SelectQuery(Bars[PreviewIndex].Query);
			return FReply::Handled();
		}

		return SLeafWidget::OnKeyDown(Geometry, Event);
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		return FVector2D(200., 24.);
	}

	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override
	{
		IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		if (!Debugger)
		{
			ClearBars();
			return;
		}
		if (Generation != Model->GetSessionGeneration())
		{
			ClearBars();
			Generation = Model->GetSessionGeneration();
		}

		const TRange<double> Range = Debugger->GetCurrentViewRange();
		if (!Range.HasLowerBound() || !Range.HasUpperBound())
		{
			ClearBars();
			return;
		}

		const double Begin = Range.GetLowerBoundValue();
		const double End = Range.GetUpperBoundValue();
		const uint64 IndexBuilds = Model->GetPathfindingViewModel().IndexBuilds;
		if (Begin != RangeBegin || End != RangeEnd || Revision != IndexBuilds)
		{
			RangeBegin = Begin;
			RangeEnd = End;
			Revision = IndexBuilds;
			FNavigationPathfindingTrack::BuildBars(*Model, MeshId, OwnerId, Begin, End, Bars);
			RemapPreview();
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry,
		const FSlateRect& CullingRect, FSlateWindowElementList& DrawElements, int32 LayerId,
		const FWidgetStyle& Style, bool bParentEnabled) const override
	{
		const double Width = Geometry.GetLocalSize().X;
		const double Scale = Width / FMath::Max(0.000001, RangeEnd - RangeBegin);
		const FSlateBrush* const Brush = FAppStyle::GetBrush("WhiteBrush");
		for (const FNavigationPathfindingTimelineBar& Bar : Bars)
		{
			const double X = FMath::Clamp((Bar.Begin - RangeBegin) * Scale, 0., Width);
			const double Right = FMath::Clamp((Bar.End - RangeBegin) * Scale, 0., Width);
			const FLinearColor Color = Bar.bPartial ? FLinearColor(1.f, 0.65f, 0.15f) :
				Bar.RawResult == static_cast<uint8>(ENavigationQueryResult::Success) ? FLinearColor(0.25f, 0.85f, 0.45f) :
				FLinearColor(1.f, 0.25f, 0.3f);
			if (!Bar.bNoSolve)
			{
				FSlateDrawElement::MakeBox(DrawElements, LayerId, Geometry.ToPaintGeometry(
					FVector2f(FVector2D(FMath::Max(2., Right - X), 8.)), FSlateLayoutTransform(FVector2f(FVector2D(X, 8.)))), Brush,
					ESlateDrawEffect::None, Color);
			}

			if (Bar.Begin >= RangeBegin && Bar.Begin <= RangeEnd)
			{
				FSlateDrawElement::MakeBox(DrawElements, LayerId + 1, Geometry.ToPaintGeometry(
					FVector2f(3.f, 18.f), FSlateLayoutTransform(FVector2f(FVector2D(X - 1., 3.)))), Brush,
					ESlateDrawEffect::None, Color);
			}
		}

		return LayerId + 1;
	}

	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		TArray<FNavigationPathfindingQueryKey> Keys;
		FNavigationPathfindingTrack::HitBars(Bars, RangeBegin, RangeEnd, Geometry.GetLocalSize().X,
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).X, Keys);
		if (!bFocused || !Keys.IsEmpty())
		{
			PreviewBar(Keys.IsEmpty() ? INDEX_NONE : Bars.IndexOfByPredicate([Key = Keys[0]](const FNavigationPathfindingTimelineBar& Bar)
			{
				return Bar.Query == Key;
			}));
		}
		SetToolTipText(GetPreviewToolTip(Keys.Num()));
		return FReply::Unhandled();
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		return OnMouseButtonDown(Geometry, Event);
	}

	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}

		TArray<FNavigationPathfindingQueryKey> Keys;
		FNavigationPathfindingTrack::HitBars(Bars, RangeBegin, RangeEnd, Geometry.GetLocalSize().X,
			Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).X, Keys);
		if (Keys.IsEmpty())
		{
			return FReply::Unhandled();
		}

		if (Keys.Num() == 1)
		{
			Model->GetPathfindingViewModel().SelectQuery(Keys[0]);
		}
		else
		{
			FMenuBuilder Menu(true, nullptr);
			const TSharedRef<const TArray<FNavigationPathfindingQueryKey>> MenuKeys = MakeShared<TArray<FNavigationPathfindingQueryKey>>(MoveTemp(Keys));
			BuildOverlapMenu(Menu, MenuKeys, 0, MenuKeys->Num());

			FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), Menu.MakeWidget(),
				Event.GetScreenSpacePosition(), FPopupTransitionEffect::ContextMenu);
		}

		return FReply::Handled();
	}

private:
	friend class FNavigationPathfindingTimelineRoutingTest;
	friend class FNavigationPathfindingTimelinePreviewTest;

	void BuildOverlapMenu(FMenuBuilder& Menu, TSharedRef<const TArray<FNavigationPathfindingQueryKey>> Keys, int32 Begin, int32 End)
	{
		constexpr int32 EntriesPerMenu = 32;
		if (End - Begin > EntriesPerMenu)
		{
			const int32 GroupSize = FMath::DivideAndRoundUp(End - Begin, EntriesPerMenu);
			for (int32 Index = Begin; Index < End; Index += GroupSize)
			{
				const int32 GroupEnd = FMath::Min(Index + GroupSize, End);
				Menu.AddSubMenu(FText::Format(LOCTEXT("OverlapGroup", "Pathfinds {0} to {1}"),
					FText::AsNumber(Index + 1), FText::AsNumber(GroupEnd)), FText::GetEmpty(),
					FNewMenuDelegate::CreateSP(this, &SNavigationPathfindingTimeline::BuildOverlapMenu, Keys, Index, GroupEnd));
			}
			return;
		}
		const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		for (int32 Index = Begin; Index < End; ++Index)
		{
			const FNavigationPathfindingQueryKey Key = (*Keys)[Index];
			const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Key);
			if (!Query)
			{
				continue;
			}
			Menu.AddMenuEntry(FText::Format(LOCTEXT("OverlapChoice", "Pathfind #{0} - {1} - {2} - {3} s"),
				View.GetIdText(Key.QueryId), View.GetOwnerLabel(Query->OwnerId, View.ResolveWorld(*Query)),
				View.GetResultText(*Query), FText::AsNumber(Query->RecordingTime)), FText::GetEmpty(), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([ReadModel = Model, Key]()
				{
					ReadModel->GetPathfindingViewModel().SelectQuery(Key);
				})));
		}
	}

	FText GetPreviewToolTip(int32 OverlapCount = 1) const
	{
		const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(PreviewTarget.Query);
		if (!Query)
		{
			return FText::GetEmpty();
		}
		const FText Duration = Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt ?
			LOCTEXT("NoSolve", "No solve") : UE::Navigation::Rewind::GetPathfindingDurationText(Query->DurationSeconds);
		const FText Detail = Query->bPartial && Query->HasPoints() ? FText::Format(LOCTEXT("TooltipGap", "Destination gap: {0}"),
			UE::Navigation::Rewind::GetPathfindingLengthText(FVector::Distance(Query->GetLastPointLocation(), Query->End))) :
			Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt ? View.GetFailureText(*Query) : FText::GetEmpty();
		const FText Hint = OverlapCount > 1 ? FText::Format(LOCTEXT("OverlapHint", "{0} pathfinds overlap here. Click to choose one."), OverlapCount) :
			LOCTEXT("SelectHint", "Click to select this pathfind.");
		return FText::Format(LOCTEXT("QueryTooltip", "Pathfind #{0}  {1}\n{2}\nSolve: {3}\n{4}\n{5}"),
			View.GetIdText(Query->Id), View.GetOwnerLabel(Query->OwnerId, View.ResolveWorld(*Query)),
			View.GetResultText(*Query), Duration, Detail, Hint);
	}

	void RemapPreview()
	{
		PreviewIndex = Bars.IndexOfByPredicate([this](const FNavigationPathfindingTimelineBar& Bar)
		{
			return Bar.Query == PreviewTarget.Query;
		});
		if (PreviewIndex == INDEX_NONE)
		{
			PreviewBar(INDEX_NONE);
		}
	}

	void ClearBars()
	{
		PreviewBar(INDEX_NONE);
		Bars.Reset();
		Invalidate(EInvalidateWidgetReason::Paint);
		Revision = MAX_uint64;
	}

	void PreviewBar(int32 Index)
	{
		FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		View.ClearFocusedPreview(PreviewTarget, this);
		View.ClearPreview(PreviewTarget, this);
		PreviewIndex = Index;
		PreviewTarget = Bars.IsValidIndex(Index) ? FNavigationPathfindingTarget{Bars[Index].Query} : FNavigationPathfindingTarget{};
		SetToolTipText(GetPreviewToolTip());
		if (PreviewTarget.Query.QueryId)
		{
			if (bFocused)
			{
				View.SetFocusedPreview(PreviewTarget, this);
			}
			else
			{
				View.PreviewItem(PreviewTarget, this);
			}
		}
	}

	TSharedPtr<FNavigationEventReadModel> Model;
	FNavigationPathfindingTarget PreviewTarget;
	int32 PreviewIndex = INDEX_NONE;
	bool bFocused = false;
	uint64 MeshId = 0;
	uint64 OwnerId = 0;
	uint64 Revision = MAX_uint64;
	uint64 Generation = 0;
	double RangeBegin = 0.;
	double RangeEnd = 1.;
	TArray<FNavigationPathfindingTimelineBar> Bars;
};

FNavigationPathfindingTrack::FNavigationPathfindingTrack(TSharedRef<FNavigationEventReadModel> InModel,
	RewindDebugger::FObjectId InObjectId, TOptional<uint64> InOwner, bool bInShowMeshName)
	: Model(InModel), ObjectId(InObjectId), OwnerId(InOwner), Generation(InModel->GetSessionGeneration()), bShowMeshName(bInShowMeshName)
{
}

FName FNavigationPathfindingTrack::GetNameInternal() const
{
	if (bShowMeshName && !OwnerId.IsSet())
	{
		return FName(*FString::Printf(TEXT("PathfindMesh_%llu"), ObjectId.GetMainId()));
	}

	return OwnerId.IsSet() ? FName(*FString::Printf(TEXT("PathfindOwner_%llu"), OwnerId.GetValue())) : FName("Pathfinds");
}

FText FNavigationPathfindingTrack::GetDisplayNameInternal() const
{
	if (bShowMeshName && !OwnerId.IsSet())
	{
		const FNavigationRecordedMesh* const Mesh = Model->FindMesh(ObjectId);
		return FText::Format(LOCTEXT("MeshGroup", "Pathfinds - {0}"),
			Mesh ? FText::FromString(Mesh->Name) : LOCTEXT("RecordedMesh", "Recorded navigation data"));
	}

	return OwnerId.IsSet() ? Model->GetPathfindingViewModel().GetOwnerLabel(OwnerId.GetValue()) : LOCTEXT("Pathfinds", "Pathfinds");
}

bool FNavigationPathfindingTrack::UpdateInternal()
{
	const bool bSessionChanged = Generation != Model->GetSessionGeneration();
	if (bSessionChanged)
	{
		Generation = Model->GetSessionGeneration();
		OwnerIds.Reset();
		Children.Reset();
		CachedOwnerRevision = MAX_uint64;
	}
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	return UpdateOwners(Debugger ? Debugger->GetCurrentViewRange() : TRange<double>::All()) || bSessionChanged;
}

bool FNavigationPathfindingTrack::UpdateOwners(const TRange<double>& Range)
{
	if (OwnerId.IsSet())
	{
		return false;
	}

	FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
	if (Generation == Model->GetSessionGeneration() && CachedOwnerRevision == View.IndexBuilds
		&& CachedOwnerRange == Range)
	{
		return false;
	}

	CachedOwnerRevision = View.IndexBuilds;
	CachedOwnerRange = Range;
	TArray<uint64> RecordedOwners;
	if (Generation == Model->GetSessionGeneration() && !Range.IsEmpty())
	{
		View.ReadOwners(ObjectId.GetMainId(), RecordedOwners);
		const double Begin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
		const double End = Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX;
		RecordedOwners.RemoveAll([this, Begin, End](uint64 RecordedOwner)
		{
			TArray<FNavigationPathfindingTimelineBar> Bars;
			BuildBars(*Model, ObjectId.GetMainId(), RecordedOwner, Begin, End, Bars);
			return Bars.IsEmpty();
		});
	}

	if (RecordedOwners == OwnerIds)
	{
		return false;
	}

	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Updated;
	for (const uint64 RecordedOwner : RecordedOwners)
	{
		const int32 Existing = OwnerIds.Find(RecordedOwner);
		Updated.Add(Children.IsValidIndex(Existing) ? Children[Existing] :
			MakeShared<FNavigationPathfindingTrack>(Model, ObjectId, RecordedOwner));
	}

	OwnerIds = MoveTemp(RecordedOwners);
	Children = MoveTemp(Updated);
	return true;
}

uint64 FNavigationPathfindingTrack::GetObjectIdInternal() const
{
	return ObjectId.GetMainId();
}

TSharedPtr<SWidget> FNavigationPathfindingTrack::GetTimelineViewInternal()
{
	if (!OwnerId.IsSet())
	{
		return nullptr;
	}

	return SNew(SNavigationPathfindingTimeline).Model(Model).MeshId(ObjectId.GetMainId()).OwnerId(OwnerId.Get(0)).Generation(Generation);
}

TSharedPtr<SWidget> FNavigationPathfindingTrack::GetDetailsViewInternal()
{
	Model->GetPathfindingViewModel().FocusOwner(Generation, OwnerId);
	const TSharedRef<SNavigationDetails> Details = SNew(SNavigationDetails).Model(Model)
		.ObjectId(Generation == Model->GetSessionGeneration() ? ObjectId : RewindDebugger::FObjectId());
	Model->DetailsWidget = Details;
	return Details;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FNavigationPathfindingTrack::GetChildrenInternal(
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const
{
	return MakeArrayView(Children);
}

void FNavigationPathfindingTrack::BuildBars(FNavigationEventReadModel& Model, uint64 MeshId, uint64 OwnerId,
	double Begin, double End, TArray<FNavigationPathfindingTimelineBar>& OutBars)
{
	FNavigationPathfindingViewModel& View = Model.GetPathfindingViewModel();
	FNavigationPathfindingScope Scope;
	Scope.OwnerIds.Add(OwnerId);
	Scope.End = End;
	TArray<FNavigationPathfindingViewModel::FQueryPtr> Queries;
	View.ReadQueries(Scope, Queries);
	OutBars.Reset();
	for (const FNavigationPathfindingViewModel::FQueryPtr& Query : Queries)
	{
		const bool bNoSolve = Query->Kind == UE::Navigation::EPathfindingRecordKind::RejectedAttempt;
		if (MeshId && View.ResolveNavmesh(*Query) != MeshId)
		{
			continue;
		}

		const double QueryEnd = Query->RecordingTime + Query->DurationSeconds;
		if (QueryEnd >= Begin)
		{
			OutBars.Add({View.MakeKey(Query->Id), Query->RecordingTime, QueryEnd, Query->Result, Query->bPartial,
				bNoSolve});
		}
	}
}

void FNavigationPathfindingTrack::HitBars(const TArray<FNavigationPathfindingTimelineBar>& Bars,
	double Begin, double End, double Width, double X, TArray<FNavigationPathfindingQueryKey>& OutKeys)
{
	OutKeys.Reset();
	const double Scale = Width / FMath::Max(0.000001, End - Begin);
	for (const FNavigationPathfindingTimelineBar& Bar : Bars)
	{
		const double Left = FMath::Clamp((Bar.Begin - Begin) * Scale, 0., Width);
		const double Right = FMath::Max(Left + 2., FMath::Clamp((Bar.End - Begin) * Scale, 0., Width));
		if (X >= Left - 3. && X <= Right + 3.)
		{
			OutKeys.Add(Bar.Query);
		}
	}
}

FNavigationPathfindingOwnerTrack::FNavigationPathfindingOwnerTrack(
	TSharedRef<FNavigationEventReadModel> InModel, RewindDebugger::FObjectId InObjectId)
	: Model(InModel), ObjectId(InObjectId), Generation(InModel->GetSessionGeneration())
{
	Model->RegisterNavigationTrack(this);
}

FNavigationPathfindingOwnerTrack::~FNavigationPathfindingOwnerTrack()
{
	Model->UnregisterNavigationTrack(this);
}

bool FNavigationPathfindingOwnerTrack::HasQueriesForObject(const FNavigationEventReadModel& Model, uint64 ObjectId)
{
	if (!ObjectId || Model.HasMesh(RewindDebugger::FObjectId(ObjectId)))
	{
		return false;
	}

	bool bHasQueries = false;
	Model.ReadPathfindingQueriesForObject(ObjectId, [&bHasQueries](const UE::Navigation::FPathfindingRecord& Query)
	{
		bHasQueries = true;
	});
	return bHasQueries;
}

FName FNavigationPathfindingOwnerTrack::GetNameInternal() const
{
	return FName("NavigationPathfinds");
}

FText FNavigationPathfindingOwnerTrack::GetDisplayNameInternal() const
{
	return LOCTEXT("OwnerNavigation", "Navigation pathfinds");
}

bool FNavigationPathfindingOwnerTrack::UpdateInternal()
{
	const bool bSessionChanged = Generation != Model->GetSessionGeneration();
	if (bSessionChanged)
	{
		Generation = Model->GetSessionGeneration();
		MeshIds.Reset();
		Children.Reset();
		CachedRevision = MAX_uint64;
	}
	if (Generation == Model->GetSessionGeneration() && CachedRevision == Model->PathfindingRevision)
	{
		bool bChildrenChanged = false;
		for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
		{
			bChildrenChanged |= Child->Update();
		}

		return bChildrenChanged;
	}

	CachedRevision = Model->PathfindingRevision;
	TArray<uint64> RecordedMeshes;
	if (Generation == Model->GetSessionGeneration())
	{
		const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		Model->ReadPathfindingQueriesForObject(ObjectId.GetMainId(), [&RecordedMeshes, &View](const UE::Navigation::FPathfindingRecord& Query)
		{
			const uint64 MeshId = View.ResolveNavmesh(Query);
			if (MeshId)
			{
				RecordedMeshes.AddUnique(MeshId);
			}
		});
		RecordedMeshes.Sort();
	}

	bool bChildrenChanged = bSessionChanged || RecordedMeshes != MeshIds;
	if (bChildrenChanged)
	{
		TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Updated;
		for (const uint64 MeshId : RecordedMeshes)
		{
			const int32 Existing = MeshIds.Find(MeshId);
			Updated.Add(Children.IsValidIndex(Existing) ? Children[Existing] :
				MakeShared<FNavigationPathfindingTrack>(Model, RewindDebugger::FObjectId(MeshId), TOptional<uint64>(), true));
		}

		MeshIds = MoveTemp(RecordedMeshes);
		Children = MoveTemp(Updated);
	}

	for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
	{
		bChildrenChanged |= Child->Update();
	}
	return bChildrenChanged;
}

uint64 FNavigationPathfindingOwnerTrack::GetObjectIdInternal() const
{
	return ObjectId.GetMainId();
}

TSharedPtr<SWidget> FNavigationPathfindingOwnerTrack::GetDetailsViewInternal()
{
	TSet<uint64> Owners;
	if (Generation == Model->GetSessionGeneration())
	{
		Model->ReadPathfindingQueriesForObject(ObjectId.GetMainId(), [&Owners](const UE::Navigation::FPathfindingRecord& Query)
		{
			Owners.Add(Query.OwnerId);
		});
	}

	Model->GetPathfindingViewModel().FocusOwners(Generation, MoveTemp(Owners));
	const TSharedRef<SNavigationDetails> Details = SNew(SNavigationDetails).Model(Model);
	Model->DetailsWidget = Details;
	return Details;
}

TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> FNavigationPathfindingOwnerTrack::GetChildrenInternal(
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const
{
	return MakeArrayView(Children);
}

#undef LOCTEXT_NAMESPACE

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationPathfindingTimelineTests.inl"
#endif
