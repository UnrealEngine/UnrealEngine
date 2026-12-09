// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Delegates/Delegate.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Docking/TabManager.h"
#include "Features/IModularFeatures.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerExtension.h"
#include "IRewindDebuggerTrackCreator.h"
#include "LevelEditor.h"
#include "Logging/LogMacros.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationRecordingControl.h"
#include "NavigationMeshActivity.h"
#include "NavigationObjectResolver.h"
#include "NavigationInsightsApi.h"
#include "NavigationInsightsLibrary.h"
#include "NavigationPerfStats.h"
#include "NavigationRewindLog.h"
#include "NavigationRewindRenderingComponent.h"
#include "NavigationRewindSettings.h"
#include "NavigationRewindToolbar.h"
#include "NavigationStateModel.h"
#include "NavigationTilesTrace.h"
#include "NavigationEventReadModel.h"
#include "NavigationPathfindingDrawData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "NavigationPathfindingViewModel.h"
#include "NavigationPathfindingTrack.h"
#include "RewindDebuggerTrack.h"
#include "SNavigationDetails.h"
#include "SNavigationStateTimeline.h"
#include "SNavigationViewportOverlay.h"
#include "SLevelViewport.h"
#include "Misc/Optional.h"
#include "Templates/Atomic.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "NavigationRewindDebugger"

DEFINE_LOG_CATEGORY(LogNavigationRewind);

namespace UE::Navigation::Rewind
{
	static TAtomic<int32> CallbackSampleLimit{0};
	static TAtomic<uint32> CallbackGeneration{0};
	static TAtomic<uint64> CallbackInvocation{0};
	static TAtomic<int32> CallbackSamples[
		static_cast<int32>(FNavigationRewindCallbackScope::ECallback::Count)]{};

	/** The cursor counts as following a live recording when it is this close to the recording end. */
	static constexpr double GLiveOverlayTailSeconds = 0.1;
	static float GLiveOverlayRefreshSeconds = 0.25f;
	static FAutoConsoleVariableRef CVarLiveOverlayRefreshSeconds(
		TEXT("NavigationRewind.LiveOverlayRefreshSeconds"),
		GLiveOverlayRefreshSeconds,
		TEXT("Seconds between rebuilds of the viewport overlay while the cursor follows a live recording and only time or recorded data changed. 0 rebuilds on every change."),
		ECVF_Default);
}

FNavigationRewindCallbackScope::FNavigationRewindCallbackScope(ECallback Callback)
{
	if (!UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
	{
		return;
	}

	using namespace UE::Navigation::Rewind;
	const int32 Limit = CallbackSampleLimit.Load();
	const int32 Index = static_cast<int32>(Callback);
	if (Limit <= 0 || Index < 0 || Index >= static_cast<int32>(ECallback::Count)
		|| CallbackSamples[Index].Load() >= Limit)
	{
		return;
	}

	Sample = CallbackSamples[Index].IncrementExchange() + 1;
	if (Sample > Limit)
	{
		return;
	}

	static const TCHAR* const Names[] =
	{
		TEXT("ExtensionUpdate"), TEXT("AnalysisSessionOpened"), TEXT("AnalysisSessionClosed"),
		TEXT("ExtensionClear"), TEXT("ModuleShutdown"), TEXT("ViewportTick"),
		TEXT("RenderingSetState"), TEXT("RenderingCreateSceneProxy"),
		TEXT("RenderingCreateRenderState"), TEXT("RenderingDestroyRenderState"),
		TEXT("ControllerInitialize"), TEXT("ControllerTick"), TEXT("ControllerStatus"),
		TEXT("ControllerRefresh"), TEXT("ControllerReset"), TEXT("ControllerShutdown")
	};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ECallback::Count));
	Name = Names[Index];
	Generation = CallbackGeneration.Load();
	Invocation = CallbackInvocation.IncrementExchange() + 1;
	bLog = true;
	UE_LOGF(LogNavigationRewind, Verbose,
		"NavigationCallback callback=%ls phase=enter sample=%d generation=%u invocation=%llu",
		Name, Sample, Generation, Invocation);
}

FNavigationRewindCallbackScope::~FNavigationRewindCallbackScope()
{
	if (bLog)
	{
		UE_LOGF(LogNavigationRewind, Verbose,
			"NavigationCallback callback=%ls phase=exit sample=%d generation=%u invocation=%llu",
			Name, Sample, Generation, Invocation);
	}
}

void FNavigationRewindCallbackScope::SetSampleLimit(int32 SampleLimit)
{
	using namespace UE::Navigation::Rewind;
	CallbackSampleLimit.Store(0);
	for (TAtomic<int32>& Samples : CallbackSamples)
	{
		Samples.Store(0);
	}

	const uint32 Generation = CallbackGeneration.IncrementExchange() + 1;
	const int32 Limit = FMath::Clamp(SampleLimit, 0, 64);
	CallbackSampleLimit.Store(Limit);
	UE_LOGF(LogNavigationRewind, Display,
		"NavigationCallbacks sample_limit=%d generation=%u", Limit, Generation);
}

static TSharedRef<SWidget> MakeNavigationDetails(const TSharedRef<FNavigationEventReadModel>& Model,
	uint64 SessionGeneration, const RewindDebugger::FObjectId& ObjectId)
{
	const RewindDebugger::FObjectId CurrentObjectId = SessionGeneration == Model->GetSessionGeneration() ?
		ObjectId : RewindDebugger::FObjectId();
	const TSharedRef<SNavigationDetails> Details = SNew(SNavigationDetails).Model(Model).ObjectId(CurrentObjectId);
	Model->DetailsWidget = Details;
	return Details;
}

/**
 * The hidden primary child of a navmesh object row. The Rewind Debugger takes the details of an object row from its
 * primary child, so selecting the row shows the same details as its Navigation child.
 */
class FNavigationObjectDetailsTrack final : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FNavigationObjectDetailsTrack(TSharedRef<FNavigationEventReadModel> InModel, const RewindDebugger::FObjectId& InObjectId)
		: Model(InModel), ObjectId(InObjectId), SessionGeneration(InModel->GetSessionGeneration())
	{
	}

private:
	virtual FName GetNameInternal() const override
	{
		return FName(UE::Navigation::Rewind::NavigationObjectDetailsTrackName);
	}

	virtual uint64 GetObjectIdInternal() const override
	{
		return ObjectId.GetMainId();
	}

	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override
	{
		return MakeNavigationDetails(Model, SessionGeneration, ObjectId);
	}

	TSharedRef<FNavigationEventReadModel> Model;
	RewindDebugger::FObjectId ObjectId;
	uint64 SessionGeneration = 0;
};

class FNavigationTrack final : public RewindDebugger::FRewindDebuggerTrack
{
public:
	FNavigationTrack(TSharedRef<FNavigationEventReadModel> InModel,
		const RewindDebugger::FObjectId& InObjectId, FName InName,
		ENavigationTimeline InMode = ENavigationTimeline::Overview, FString InSource = FString())
		: Model(InModel), ObjectId(InObjectId), Name(InName), Mode(InMode), Source(MoveTemp(InSource))
	{
		SessionGeneration = Model->GetSessionGeneration();
		if (Mode == ENavigationTimeline::Overview && Name == FName("Navigation"))
		{
			Model->RegisterNavigationTrack(this);
			Children.Add(MakeShared<FNavigationTrack>(Model, ObjectId, FName("DirtySources"), ENavigationTimeline::Sources));
			Children.Add(MakeShared<FNavigationPathfindingTrack>(Model, ObjectId));
			Children.Add(MakeShared<FNavigationTrack>(Model, ObjectId, FName("Waiting"), ENavigationTimeline::Waiting));
			Children.Add(MakeShared<FNavigationTrack>(Model, ObjectId, FName("BuildTime"), ENavigationTimeline::BuildTime));
			Children.Add(MakeShared<FNavigationTrack>(Model, ObjectId, FName("Polygons"), ENavigationTimeline::Polygons));
		}
	}

	virtual ~FNavigationTrack() override
	{
		Model->UnregisterNavigationTrack(this);
	}

private:
	friend class FNavigationDirtySourcesRangeTest;

	TArray<FNavigationDirtySourceSummary> ReadDirtySources(const TRange<double>& Range) const
	{
		if (SessionGeneration != Model->GetSessionGeneration() || Range.IsEmpty())
		{
			return {};
		}

		const double Begin = Range.HasLowerBound() ? Range.GetLowerBoundValue() : -DBL_MAX;
		const double End = Range.HasUpperBound() ? Range.GetUpperBoundValue() : DBL_MAX;
		FNavigationCursorState State;
		Model->StateModel.ReadAt(End, 1., State);
		const FNavigationCursorMesh* const Mesh = State.Meshes.Find(ObjectId.GetMainId());
		FNavigationCursorMesh History = Mesh ? *Mesh : FNavigationCursorMesh();
		for (auto Folded = History.FoldedDirtySources.CreateIterator(); Folded; ++Folded)
		{
			const FNavigationDirtyTotals& Totals = Folded.Value().Totals;
			if (Totals.LastTime > End || (Totals.LastTime < Begin && Totals.LastCompletedTime < Begin))
			{
				Folded.RemoveCurrent();
			}
		}

		Model->StateModel.GetDirtyRequests(ObjectId.GetMainId(), Begin, End, History.DirtyRequests);
		return History.GetDirtySources(nullptr, FBox(ForceInit), End, -DBL_MAX, false);
	}

	virtual FName GetNameInternal() const override
	{
		return Name;
	}

	virtual FText GetDisplayNameInternal() const override
	{
		IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		const double Time = Debugger ? Debugger->GetScrubTime() : DBL_MAX;
		if (!Source.IsEmpty())
		{
			return FText::FromString(FString::Printf(TEXT("%s (%d)"),
				*FNavigationObjectResolver::GetDisplayName(SourceDisplayPath, Source), SourceRequestCount));
		}
		if (Name == FName("Navigation"))
		{
			const FNavigationRecordedMesh* const Mesh = Model->FindMesh(ObjectId);
			FString Label = Mesh ? Mesh->Name : TEXT("Navigation");
			// The track list asks for the name every frame, so the cursor read repeats only when the time or the model changes.
			if (CachedRemovedAtTime != Time || CachedRemovedAtRevision != Model->Revision
				|| CachedRemovedAtGeneration != SessionGeneration)
			{
				UE::Navigation::Rewind::Perf::FScope ReadPerfScope(UE::Navigation::Rewind::Perf::ESlot::CursorRead);
				FNavigationCursorState State;
				Model->StateModel.ReadAt(Time, 1., State);
				const FNavigationCursorMesh* const CursorMesh = State.Meshes.Find(ObjectId.GetMainId());
				CachedRemovedAt = CursorMesh && CursorMesh->bRemoved ? CursorMesh->RemovedTime : -1.;
				CachedRemovedAtTime = Time;
				CachedRemovedAtRevision = Model->Revision;
				CachedRemovedAtGeneration = SessionGeneration;
			}
			const double RemovedAt = CachedRemovedAt;
			if (RemovedAt >= 0.)
			{
				Label += FString::Printf(TEXT(" (removed at %.3f s)"), RemovedAt);
			}
			return FText::FromString(Label);
		}
		return Name == FName("DirtySources") ? LOCTEXT("DirtySources", "Dirty sources") :
			Name == FName("Waiting") ? LOCTEXT("WaitingTrack", "Tiles waiting / rebuilding") :
			Name == FName("BuildTime") ? LOCTEXT("BuildTimeTrack", "Tile build time") :
			FText::FromString(Model->PolygonTilesReceived == 0 && !HasPolygonChannel() ?
				TEXT("Polygons recorded (off)") : TEXT("Polygons recorded"));
	}

	bool HasPolygonChannel() const
	{
		for (const FNavigationStateEventRef& Event : Model->StateModel.GetEvents())
		{
			if (Event->NavDataId == 0 && Event->RarePayload && Event->RarePayload->Setting == FName("ai.debug.nav.Tiles.WindowTiles"))
			{
				return true;
			}
		}
		return false;
	}

	virtual bool UpdateInternal() override
	{
		const bool bSessionChanged = SessionGeneration != Model->GetSessionGeneration();
		if (bSessionChanged)
		{
			SessionGeneration = Model->GetSessionGeneration();
			SourceNames.Reset();
			SourceCounts.Reset();
			SourceRange.Reset();
			if (Name == FName("DirtySources"))
			{
				Children.Reset();
			}
		}
		if (Name != FName("DirtySources"))
		{
			// Rewind updates only the direct children of an object, so this track must update its own.
			bool bChildrenChanged = bSessionChanged;
			for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
			{
				bChildrenChanged |= Child->Update();
			}
			return bChildrenChanged;
		}
		const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
		return UpdateSources(Debugger ? Debugger->GetCurrentViewRange() : TRange<double>::All()) || bSessionChanged;
	}

	bool UpdateSources(const TRange<double>& Range)
	{
		if (SourceRange.IsSet() && SourceRange.GetValue() == Range
			&& SourceRevision == Model->StateModel.GetRevision())
		{
			return false;
		}
		SourceRange = Range;
		SourceRevision = Model->StateModel.GetRevision();
		TArray<FString> Names;
		TMap<FString, int32> Counts;
		TMap<FString, FString> Paths;
		for (const FNavigationDirtySourceSummary& Summary : ReadDirtySources(Range))
		{
			Names.Add(Summary.Source);
			Counts.Add(Summary.Source, Summary.Totals.Requests);
			Paths.Add(Summary.Source, Summary.SourcePath);
		}
		Names.Sort();
		bool bChanged = !Counts.OrderIndependentCompareEqual(SourceCounts) || Names != SourceNames;
		SourceCounts = MoveTemp(Counts);
		if (Names != SourceNames)
		{
			TMap<FString, TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> PreviousChildren;
			for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
			{
				const TSharedPtr<FNavigationTrack> SourceTrack = StaticCastSharedPtr<FNavigationTrack>(Child);
				PreviousChildren.Add(SourceTrack->Source, Child);
			}

			SourceNames = Names;
			Children.Reset();
			for (const FString& SourceName : Names)
			{
				const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>* const Previous = PreviousChildren.Find(SourceName);
				Children.Add(Previous ? *Previous :
					MakeShared<FNavigationTrack>(Model, ObjectId, FName(*SourceName), ENavigationTimeline::Sources, SourceName));
			}
		}
		for (const TSharedPtr<RewindDebugger::FRewindDebuggerTrack>& Child : Children)
		{
			const TSharedPtr<FNavigationTrack> SourceTrack = StaticCastSharedPtr<FNavigationTrack>(Child);
			const FString Path = Paths.FindRef(SourceTrack->Source);
			bChanged |= SourceTrack->SourceDisplayPath != Path;
			SourceTrack->SourceDisplayPath = Path;
			SourceTrack->SourceRequestCount = SourceCounts.FindRef(SourceTrack->Source);
		}
		return bChanged;
	}

	virtual uint64 GetObjectIdInternal() const override
	{
		return ObjectId.GetMainId();
	}

	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override
	{
		return SNew(SNavigationStateTimeline).Model(Model).ObjectId(ObjectId).Mode(Mode).Source(Source);
	}

	virtual TSharedPtr<SWidget> GetDetailsViewInternal() override
	{
		if (!Source.IsEmpty() && SessionGeneration == Model->GetSessionGeneration()
			&& Model->IsMeshEligible(ObjectId.GetMainId()))
		{
			Model->SelectedSource = Source;
		}

		return MakeNavigationDetails(Model, SessionGeneration, ObjectId);
	}

	virtual TConstArrayView<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> GetChildrenInternal(
		TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>>& OutTracks) const override
	{
		return MakeArrayView(Children);
	}

	TSharedRef<FNavigationEventReadModel> Model;
	uint64 SessionGeneration = 0;
	RewindDebugger::FObjectId ObjectId;
	FName Name;
	ENavigationTimeline Mode;
	FString Source;
	FString SourceDisplayPath;
	int32 SourceRequestCount = 0;
	mutable double CachedRemovedAt = -1.;
	mutable double CachedRemovedAtTime = -DBL_MAX;
	mutable uint64 CachedRemovedAtRevision = MAX_uint64;
	mutable uint64 CachedRemovedAtGeneration = MAX_uint64;
	TArray<FString> SourceNames;
	TMap<FString, int32> SourceCounts;
	TOptional<TRange<double>> SourceRange;
	uint64 SourceRevision = 0;
	TArray<TSharedPtr<RewindDebugger::FRewindDebuggerTrack>> Children;
};

class FNavigationPathfindingOwnerTrackCreator final : public RewindDebugger::IRewindDebuggerTrackCreator
{
public:
	explicit FNavigationPathfindingOwnerTrackCreator(TSharedRef<FNavigationEventReadModel> InModel)
		: Model(InModel)
	{
	}

private:
	virtual FName GetTargetTypeNameInternal() const override
	{
		return FName("Object");
	}

	virtual FName GetNameInternal() const override
	{
		return FName("NavigationPathfinds");
	}

	virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& ObjectId) const override
	{
		if (IRewindDebugger* const Debugger = IRewindDebugger::Instance())
		{
			const TSharedPtr<const TraceServices::IAnalysisSession> Session = Debugger->GetAnalysisSessionAsShared();
			Model->SetSession(Session);
			const uint64 Generation = Model->GetSessionGeneration();
			if (LastRefreshFrame != GFrameCounter || LastRefreshSession.Pin() != Session
				|| LastRefreshGeneration != Generation)
			{
				Model->Refresh(Session, Generation);
				LastRefreshFrame = GFrameCounter;
				LastRefreshSession = Session;
				LastRefreshGeneration = Generation;
			}
		}
		return FNavigationPathfindingOwnerTrack::HasQueriesForObject(*Model, ObjectId.GetMainId());
	}

	virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override
	{
		Types.Add({FName("NavigationPathfinds"), LOCTEXT("OwnerPathfindingTrack", "Navigation pathfinds")});
	}

	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(
		const RewindDebugger::FObjectId& ObjectId) const override
	{
		return MakeShared<FNavigationPathfindingOwnerTrack>(Model, ObjectId);
	}
	mutable uint64 LastRefreshFrame = MAX_uint64;
	mutable uint64 LastRefreshGeneration = MAX_uint64;
	mutable TWeakPtr<const TraceServices::IAnalysisSession> LastRefreshSession;

	TSharedRef<FNavigationEventReadModel> Model;
};

class FNavigationTrackCreator final : public RewindDebugger::IRewindDebuggerTrackCreator
{
public:
	explicit FNavigationTrackCreator(TSharedRef<FNavigationEventReadModel> InModel)
		: Model(InModel)
	{
	}

private:
	virtual FName GetTargetTypeNameInternal() const override
	{
		return FName("NavigationData");
	}

	virtual FName GetNameInternal() const override
	{
		return FName("Navigation");
	}

	virtual bool HasDebugInfoInternal(const RewindDebugger::FObjectId& ObjectId) const override
	{
		// The registry track must also exist before a mesh produces its first navigation event.
		return true;
	}

	virtual void GetTrackTypesInternal(TArray<RewindDebugger::FRewindDebuggerTrackType>& Types) const override
	{
		Types.Add({FName("Navigation"), LOCTEXT("NavigationTrack", "Navigation")});
	}

	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(
		const RewindDebugger::FObjectId& ObjectId) const override
	{
		return MakeShared<FNavigationTrack>(Model, ObjectId, FName("Navigation"));
	}

	TSharedRef<FNavigationEventReadModel> Model;
};

class FNavigationObjectDetailsTrackCreator final : public RewindDebugger::IRewindDebuggerTrackCreator
{
public:
	explicit FNavigationObjectDetailsTrackCreator(TSharedRef<FNavigationEventReadModel> InModel)
		: Model(InModel)
	{
	}

private:
	virtual FName GetTargetTypeNameInternal() const override
	{
		return FName("NavigationData");
	}

	virtual FName GetNameInternal() const override
	{
		return FName(UE::Navigation::Rewind::NavigationObjectDetailsTrackName);
	}

	virtual TSharedPtr<RewindDebugger::FRewindDebuggerTrack> CreateTrackInternal(
		const RewindDebugger::FObjectId& ObjectId) const override
	{
		return MakeShared<FNavigationObjectDetailsTrack>(Model, ObjectId);
	}

	virtual bool IsCreatingPrimaryChildTrackInternal() const override
	{
		return true;
	}

	TSharedRef<FNavigationEventReadModel> Model;
};

class FNavigationRewindDebuggerExtension final : public IRewindDebuggerExtension
{
public:
	explicit FNavigationRewindDebuggerExtension(TSharedRef<FNavigationEventReadModel> InModel)
		: Model(InModel)
	{
		WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddRaw(
			this, &FNavigationRewindDebuggerExtension::OnWorldCleanup);
		const TSharedRef<FGlobalTabmanager> Tabs = FGlobalTabmanager::Get();
		ForegroundHandle = Tabs->OnTabForegrounded_Subscribe(
			FOnActiveTabChanged::FDelegate::CreateRaw(this, &FNavigationRewindDebuggerExtension::OnTabsChanged));
		ActiveTabHandle = Tabs->OnActiveTabChanged_Subscribe(
			FOnActiveTabChanged::FDelegate::CreateRaw(this, &FNavigationRewindDebuggerExtension::OnTabsChanged));
		RefreshConsumerTabs();
	}

	~FNavigationRewindDebuggerExtension()
	{
		FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
		const TSharedRef<FGlobalTabmanager> Tabs = FGlobalTabmanager::Get();
		Tabs->OnTabForegrounded_Unsubscribe(ForegroundHandle);
		Tabs->OnActiveTabChanged_Unsubscribe(ActiveTabHandle);
		FNavigationObjectResolver::CancelPendingFocus();
		ClearRendering();
	}

	virtual FString GetName() override
	{
		return TEXT("Navigation");
	}

	virtual void Update(float DeltaTime, IRewindDebugger* Debugger) override
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NavigationInsights_ExtensionUpdate);
		UE::Navigation::Rewind::Perf::LogWindow(Model->StateModel.GetEvents().Num());
		UE::Navigation::Rewind::Perf::FScope PerfScope(UE::Navigation::Rewind::Perf::ESlot::ExtensionUpdate);
		FNavigationRewindCallbackScope CallbackScope(
			FNavigationRewindCallbackScope::ECallback::ExtensionUpdate);
		if (!HasConsumer())
		{
			if (bHadConsumer)
			{
				ClearRendering();
				bHadConsumer = false;
			}

			return;
		}

		const bool bConsumerAppeared = !bHadConsumer;
		bHadConsumer = true;
		FNavigationRecordingControl::ObserveSelection(Debugger);
		RefreshDelay -= DeltaTime;
		const double CursorTime = Debugger ? Debugger->GetScrubTime() : 0.;
		const TSharedPtr<const TraceServices::IAnalysisSession> Session =
			Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
		const bool bSessionChanged = !Model->IsSessionCurrent(Session, Model->GetSessionGeneration());
		const bool bLive = Session && !Session->IsAnalysisComplete();
		const bool bRefresh = bConsumerAppeared || bSessionChanged || CursorTime != LastModelCursorTime
			|| (bLive && RefreshDelay <= 0.f) || (bWasAnalysisLive && !bLive) || bFinalRefreshPending;
		bool bModelCurrent = false;
		{
			UE::Navigation::Rewind::Perf::FScope ModelRefreshScope(UE::Navigation::Rewind::Perf::ESlot::ModelRefresh);
			bModelCurrent = RefreshModel(Debugger, bRefresh, Session);
		}
		bLastModelCurrent = bModelCurrent;
		LastModelCursorTime = CursorTime;
		bWasAnalysisLive = bLive;
		bFinalRefreshPending = false;
		UWorld* const World = Debugger ? Debugger->GetWorldToVisualize() : nullptr;
		const TSharedPtr<RewindDebugger::FRewindDebuggerTrack> SelectedTrack = Debugger ? Debugger->GetSelectedTrack() : nullptr;
		if (bModelCurrent)
		{
			// The dropdown and the toolbar follow a track picked in the Rewind Debugger tree.
			const RewindDebugger::FObjectId TrackObjectId = SelectedTrack ? SelectedTrack->GetAssociatedObjectId() : RewindDebugger::FObjectId();
			const uint64 TrackMeshId = Model->HasMesh(TrackObjectId) ? TrackObjectId.GetMainId() : 0;
			if (Model->MeshSync.ShouldApplyTrackSelection(TrackMeshId, Model->SelectedObjectId.GetMainId()))
			{
				Model->SelectMeshFromPick(TrackObjectId);
			}
		}

		// Only inspect existing pathfinding selection/hover state here; do not force an O(owners) or O(queries)
		// PathfindingViewModel::Refresh() on every ExtensionUpdate frame when no viewport overlay is active.
		const FNavigationPathfindingViewModel* const PeekedPathfindingView = Model->PeekPathfindingViewModel();
		const UE::Navigation::FPathfindingRecord* const PathfindingQuery = bModelCurrent && Model->SelectedWorldId ?
			Model->GetSelectedPathfindingQuery(Model->SelectedWorldId) : nullptr;
		// A peeked selection is only valid for the current session generation and when not superseded by a model clear.
		const bool bPeekedSelectedQueryCurrent = PeekedPathfindingView
			&& PeekedPathfindingView->SelectedQuery.QueryId != 0
			&& PeekedPathfindingView->SelectedQuery.SessionGeneration == Model->GetSessionGeneration()
			&& (Model->SelectedPathfindingQueryId != 0
				|| !PeekedPathfindingView->FindQuery(PeekedPathfindingView->SelectedQuery));
		const bool bHasSelectedQuery = bModelCurrent
			&& (Model->SelectedPathfindingQueryId != 0 || bPeekedSelectedQueryCurrent);
		const bool bHoveredQuery = bModelCurrent && PeekedPathfindingView
			&& PeekedPathfindingView->CanPreviewHoveredQuery(Model->SelectedWorldId);
		const char* const HiddenReason = !bModelCurrent ? "no_session" : bClosed ? "closed"
			: !World || World->bIsTearingDown ? "no_world"
			: !PathfindingQuery && !bHasSelectedQuery
				&& !bHoveredQuery && !bViewportInspectionRequested
				&& !Model->IsNavigationTrackSelected(SelectedTrack.Get()) ? "selection" : nullptr;
		if (HiddenReason)
		{
			SetViewportVisibility(false, HiddenReason, SelectedTrack.Get());
			ClearRendering();
			return;
		}

		FNavigationPathfindingViewModel& PathfindingView = Model->GetPathfindingViewModel();

		if (Rendering && Rendering->GetWorld() != World)
		{
			ClearRendering();
		}
		SetViewportVisibility(true, "selection", SelectedTrack.Get());

		const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
		if (!Settings->bShowNavigation)
		{
			// The overlay stays so its Show menu can turn drawing back on, and its selection stays.
			const bool bWasDrawing = Rendering.IsValid();
			ReleaseRendering();
			UpdateViewportOverlay();
			if (bWasDrawing && GEditor)
			{
				GEditor->RedrawLevelEditingViewports(false);
			}

			return;
		}

		if (!Rendering)
		{
			if (UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
			{
				UE_LOGF(LogNavigationRewind, Verbose,
					"NavigationRendering create_enter world=\"%ls\" tearing_down=%d",
					*World->GetPathName(), World->bIsTearingDown);
			}

			Rendering.Reset(NewObject<UNavigationRewindRenderingComponent>(World));
			Rendering->RegisterComponentWithWorld(World);
			HighlightRendering.Reset(NewObject<UNavigationRewindRenderingComponent>(World));
			HighlightRendering->SetDrawsLabels(false);
			HighlightRendering->RegisterComponentWithWorld(World);
			if (UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
			{
				UE_LOGF(LogNavigationRewind, Verbose,
					"NavigationRendering create_exit component=\"%ls\" world=\"%ls\" registered=%d",
					*Rendering->GetPathName(), *World->GetPathName(), Rendering->IsRegistered());
			}
		}
		UpdateViewportOverlay();

		FNavigationDrawRange DrawRange;
		double DrawCellSize = 0.;
		int32 DrawCameraZCell = 0;
		FIntPoint DrawCameraCell = FIntPoint::ZeroValue;
		FVector CameraLocation = FVector::ZeroVector;
		const double DrawDistance = FNavigationDrawRange::GetConfiguredDistance();
		if (DrawDistance > 0. && Overlay && Overlay->GetViewCameraLocation(CameraLocation))
		{
			DrawCellSize = GetDrawCellSize();
			DrawCameraCell = FNavigationDrawRange::GetCameraCell(CameraLocation, DrawCellSize);
			DrawCameraZCell = FMath::FloorToInt(CameraLocation.Z / DrawCellSize);
			// The drawing is rebuilt only when the camera enters another cell, so it covers every camera position in this cell.
			DrawRange = FNavigationDrawRange::FromCamera(CameraLocation, DrawCellSize, DrawDistance);
		}

		const bool bSameInputs = LastPathfindingSelection == Model->SelectedPathfindingQueryId
			&& LastDrawDistance == DrawDistance && LastDrawCellSize == DrawCellSize && LastDrawCameraCell == DrawCameraCell
			&& LastDrawCameraZCell == DrawCameraZCell
			&& LastPathfindingTargetRevision == PathfindingView.SelectionRevision + PathfindingView.HoverRevision
			&& LastSelection == Model->SelectedObjectId && LastWorldId == Model->SelectedWorldId
			&& LastEligibleMeshesRevision == Model->EligibleMeshesRevision
			&& LastSource == Model->SelectedSource;
		// The hover outlines change whenever the polygon under the mouse changes, also while the camera flies. They
		// have their own small drawing, so they never rebuild the whole navmesh drawing.
		const bool bSameHighlights = LastHoveredLink == Model->HoveredLink
			&& LastHoveredPolygon == Model->HoveredPolygon && bLastHoverPinned == Model->bHoverPinned
			&& LastPointerPolygon == Model->PointerPolygon && LastPointerLink == Model->PointerLink;
		const bool bSameTimeAndData = LastCursorTime == CursorTime && LastRevision == Model->StateModel.GetRevision()
			&& LastPathfindingRevision == Model->Revision;
		// While the cursor follows a live recording, time and recorded data advance every frame. Rebuilding the whole
		// overlay that often costs more the more is recorded, so it catches up at a fixed rate unless something else changed.
		const bool bFollowingLiveTail = bLive && Debugger && LastBodyTime != -DBL_MAX
			&& CursorTime >= Debugger->GetRecordingDuration() - UE::Navigation::Rewind::GLiveOverlayTailSeconds
			&& UE::Navigation::Rewind::GLiveOverlayRefreshSeconds > 0.f;
		const bool bBodyCurrent = bSameInputs && (bSameTimeAndData || (bFollowingLiveTail
			&& FPlatformTime::Seconds() - LastBodyTime < UE::Navigation::Rewind::GLiveOverlayRefreshSeconds));
		if (bBodyCurrent && bSameHighlights)
		{
			return;
		}

		const FNavigationCursorState& CursorState = CursorStateCache.ReadAt(
			Model->StateModel, Model->GetSessionGeneration(), CursorTime, Settings->KeyframeInterval);
		const TArray<uint64>& WorldMeshes = Model->GetEligibleMeshIds();
		if (!bBodyCurrent)
		{
			UpdateOverlayBody(CursorState, WorldMeshes, Settings, PathfindingQuery, CursorTime, DrawDistance, DrawCellSize,
				DrawCameraCell, DrawCameraZCell, DrawRange);
		}

		{
			UE::Navigation::Rewind::Perf::FScope HighlightScope(UE::Navigation::Rewind::Perf::ESlot::OverlayHighlight);
			HighlightRendering->SetStateIdentity(Model->GetSessionGeneration(), Model->StateModel.GetRevision());
			HighlightRendering->SetState(CursorState, Model->SelectedObjectId.GetMainId(), WorldMeshes, *Settings,
				FString(), Model->HoveredLink, Model->HoveredPolygon, Model->bHoverPinned, Model->PointerPolygon,
				Model->PointerLink, nullptr, nullptr, nullptr, nullptr, nullptr, DrawRange, true);
		}
		// Paused viewports need invalidation when selection, hover or recorded geometry changes.
		if (GEditor)
		{
			GEditor->RedrawLevelEditingViewports(false);
		}
		LastHoveredLink = Model->HoveredLink;
		LastHoveredPolygon = Model->HoveredPolygon;
		bLastHoverPinned = Model->bHoverPinned;
		LastPointerPolygon = Model->PointerPolygon;
		LastPointerLink = Model->PointerLink;
	}

	/** Rebuilds the navmesh and pathfind drawing, which costs more the more tiles are recorded. */
	void UpdateOverlayBody(const FNavigationCursorState& CursorState, const TArray<uint64>& WorldMeshes,
		const UNavigationRewindSettings* Settings, const UE::Navigation::FPathfindingRecord* PathfindingQuery,
		double CursorTime, double DrawDistance, double DrawCellSize, const FIntPoint& DrawCameraCell,
		int32 DrawCameraZCell, const FNavigationDrawRange& DrawRange)
	{
		FNavigationPathfindingViewModel& PathfindingView = Model->GetPathfindingViewModel();
		LastBodyTime = FPlatformTime::Seconds();
		UE::Navigation::Rewind::Perf::FScope BodyScope(UE::Navigation::Rewind::Perf::ESlot::OverlayBody);
		// The live drawing goes while a navmesh is drawn, even before it has recorded polygons, so the two never overlap.
		bool bDrawsNavmesh = false;
		for (const uint64 MeshId : WorldMeshes)
		{
			const FNavigationCursorMesh* const Mesh = CursorState.Meshes.Find(MeshId);
			if (Mesh && !Mesh->bRemoved && FMath::RoundToInt(255. * FMath::Clamp(Settings->OverlayOpacity, 0., 1.)) != 0
				&& (!Settings->bDrawOnlySelectedNavmesh || Model->SelectedObjectId.GetMainId() == 0
					|| MeshId == Model->SelectedObjectId.GetMainId()))
			{
				bDrawsNavmesh = true;
				DrawCellSizeFromMesh = Mesh->TileGrid.IsSet() && Mesh->TileGrid->IsValid() ? Mesh->TileGrid->TileSize : 0.;
				break;
			}
		}
		SetEditorNavMeshDrawingHidden((Settings->Overlays & 16) != 0 && bDrawsNavmesh, Model->EligibleMeshesRevision);

		const TSharedPtr<const FNavigationPathfindingDrawData> PathfindingDrawData = Model->SelectedWorldId ?
			PathfindingView.GetDrawData(Model->SelectedWorldId, Settings->DrawZOffset) : nullptr;
		const TSharedPtr<const FNavigationPathfindingDrawData> PreviewDrawData = Model->SelectedWorldId ?
			PathfindingView.GetPreviewDrawData(Model->SelectedWorldId, Settings->DrawZOffset) : nullptr;
		// The hover outlines are drawn by HighlightRendering.
		Rendering->SetState(CursorState, Model->SelectedObjectId.GetMainId(), WorldMeshes, *Settings, Model->SelectedSource,
			FNavigationLinkKey(), FNavigationPolygonKey(), false, FNavigationPolygonKey(), FNavigationLinkKey(),
			PathfindingQuery, PathfindingDrawData.Get(), &PathfindingView.SelectedItem,
			PreviewDrawData.Get(), &PathfindingView.HoveredItem, DrawRange);
		LastCursorTime = CursorTime;
		LastRevision = Model->StateModel.GetRevision();
		LastPathfindingSelection = Model->SelectedPathfindingQueryId;
		LastDrawDistance = DrawDistance;
		LastDrawCellSize = DrawCellSize;
		LastDrawCameraCell = DrawCameraCell;
		LastDrawCameraZCell = DrawCameraZCell;
		LastPathfindingRevision = Model->Revision;
		LastPathfindingTargetRevision = PathfindingView.SelectionRevision + PathfindingView.HoverRevision;
		LastSelection = Model->SelectedObjectId;
		LastWorldId = Model->SelectedWorldId;
		LastEligibleMeshesRevision = Model->EligibleMeshesRevision;
		LastSource = Model->SelectedSource;
	}

	virtual void AnalysisSessionOpened(IRewindDebugger* Debugger) override
	{
		FNavigationRewindCallbackScope CallbackScope(
			FNavigationRewindCallbackScope::ECallback::AnalysisSessionOpened);
		ClearSession(Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr);
		FNavigationRecordingControl::ObserveSelection(Debugger);
		bFinalRefreshPending = true;
		RefreshConsumerTabs();
		Update(0.f, Debugger);
	}

	virtual void AnalysisSessionClosed(IRewindDebugger* Debugger) override
	{
		FNavigationRewindCallbackScope CallbackScope(
			FNavigationRewindCallbackScope::ECallback::AnalysisSessionClosed);
		const TSharedPtr<const TraceServices::IAnalysisSession> Session =
			Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;
		StopAnalysisSession(Session);
		if (HasConsumer())
		{
			bLastModelCurrent = RefreshModel(Debugger, false, Session);
		}
	}

	void StopAnalysisSession(const TSharedPtr<const TraceServices::IAnalysisSession>& Session)
	{
		FNavigationObjectResolver::CancelPendingFocus();
		ClearRendering();
		Model->SetSession(Session);
		bFinalRefreshPending = true;
		if (Session && HasConsumer())
		{
			Model->Refresh(Session, Model->GetSessionGeneration());
			RefreshDelay = 0.5f;
			bFinalRefreshPending = false;
		}
	}

	virtual void Clear(IRewindDebugger* Debugger) override
	{
		FNavigationRewindCallbackScope CallbackScope(
			FNavigationRewindCallbackScope::ECallback::ExtensionClear);
		ClearSession(Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr);
	}

	void ClearSession(const TSharedPtr<const TraceServices::IAnalysisSession>& Session)
	{
		FNavigationObjectResolver::CancelPendingFocus();
		// SetDisplayWorld calls Clear while reusing tracks from the same analysis session.
		Model->SetSession(Session);
		ClearRendering();
		bFinalRefreshPending = true;
	}

	virtual void OnTrackListChanged(IRewindDebugger* Debugger) override
	{
		RefreshConsumerTabs();
		bFinalRefreshPending = true;
		FNavigationRecordingControl::ObserveSelection(Debugger);
	}

	bool RefreshModel(IRewindDebugger* Debugger, bool bReadProviders = true)
	{
		const TSharedPtr<const TraceServices::IAnalysisSession> Session =
			Debugger ? Debugger->GetAnalysisSessionAsShared() : nullptr;

		return RefreshModel(Debugger, bReadProviders, Session);
	}

	bool RefreshModel(IRewindDebugger* Debugger, bool bReadProviders,
		const TSharedPtr<const TraceServices::IAnalysisSession>& Session)
	{
		if (Model->SetSession(Session))
		{
			ClearRendering();
			RefreshDelay = 0.f;
		}

		if (!Debugger || !Session)
		{
			return false;
		}

		const uint64 Generation = Model->GetSessionGeneration();
		if (bReadProviders)
		{
			if (!Model->Refresh(Session, Generation))
			{
				return false;
			}

			RefreshDelay = 0.5f;
		}

		FNavigationNativeWorldObservation Native;
		int32 AcceptedWorlds = 0;
		for (const TPair<uint64, FNavigationWorldCandidate>& World : Model->GetWorldMetadata())
		{
			if (Debugger->ShouldDisplayWorld(World.Key))
			{
				Native.WorldId = World.Key;
				Native.Role = World.Value.Role;
				++AcceptedWorlds;
			}
		}

		Native.bProviderKnown = AcceptedWorlds == 1;
		if (!Native.bProviderKnown)
		{
			Native = FNavigationNativeWorldObservation();
		}

		return Model->IsSessionCurrent(Session, Generation) && Model->CommitWorldSelection(Generation, Native);
	}

	void OnTabsChanged(TSharedPtr<SDockTab>, TSharedPtr<SDockTab>)
	{
		RefreshConsumerTabs();
		FNavigationRecordingControl::ObserveSelection(IRewindDebugger::Instance());
		if (!HasConsumer())
		{
			ClearRendering();
			bHadConsumer = false;
		}
	}

	void RefreshConsumerTabs()
	{
		const bool bHadTabs = bTabsPresent;
		FLevelEditorModule* const LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<FTabManager> Tabs = LevelEditor ? LevelEditor->GetLevelEditorTabManager() : nullptr;
		const TSharedPtr<SDockTab> NewDetails = Tabs ? Tabs->FindExistingLiveTab(FName("RewindDebuggerDetails2")) : nullptr;
		const TSharedPtr<SDockTab> NewTimeline = Tabs ? Tabs->FindExistingLiveTab(FName("RewindDebugger2")) : nullptr;
		bFinalRefreshPending |= DetailsTab.Pin() != NewDetails || TimelineTab.Pin() != NewTimeline;
		DetailsTab = NewDetails;
		TimelineTab = NewTimeline;
		bTabsPresent = DetailsTab.IsValid() || TimelineTab.IsValid();
		if (bHadTabs && !bTabsPresent)
		{
			FNavigationObjectResolver::CancelPendingFocus();
		}
	}

	bool HasConsumer()
	{
		if (!bTabsPresent)
		{
			return !bClosed && (bViewportInspectionRequested || FNavigationObjectResolver::HasPendingFocus());
		}

		const TSharedPtr<SDockTab> Details = DetailsTab.Pin();
		const TSharedPtr<SDockTab> Timeline = TimelineTab.Pin();
		// Rewind exposes track visibility through getters; observe them only while its timeline tab is open.
		const bool bDetailsOpen = Details && Details->GetParent().IsValid();
		const bool bTimelineOpen = Timeline && Timeline->GetParent().IsValid();
		bTabsPresent = bDetailsOpen || bTimelineOpen;
		if (!bTabsPresent)
		{
			FNavigationObjectResolver::CancelPendingFocus();
		}

		return (!bClosed && (bViewportInspectionRequested || FNavigationObjectResolver::HasPendingFocus()))
			|| bDetailsOpen || (bTimelineOpen && Timeline->IsForeground());
	}

	void RequestViewportInspection(bool bRequested)
	{
		bFinalRefreshPending |= bRequested && !bViewportInspectionRequested;
		bViewportInspectionRequested = bRequested;
	}
	bool InspectPathfinding(FNavigationPathfindingTarget Target, SNavigationViewportOverlay::ECardTab Tab)
	{
		if (!Overlay)
		{
			return false;
		}
		const FNavigationPathfindingViewModel& View = Model->GetPathfindingViewModel();
		const FNavigationPathfindingViewModel::FQueryPtr Query = View.FindQuery(Target.Query);
		if (Query)
		{
			FNavigationObjectResolver::SelectRecordedWorld(View.ResolveWorld(*Query));
		}

		Overlay->ShowPathfindingTarget(Target, Tab);
		TArray<FString> Lines;
		Overlay->CollectPathfindingWidgetDiagnostics(Lines);
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogNavigationRewind, Display, "%ls", *Line);
		}
		return true;
	}

	/** The viewport card, or null while the viewport cannot show it. */
	SNavigationViewportOverlay* GetOverlay() const
	{
		return Overlay.Get();
	}

	int32 GetViewerWindowCount() const
	{
		return Rendering ? Rendering->GetViewerWindowCount() : 0;
	}

	void CollectDiagnostics(double RequestedTime, double ActualTime,
		const FNavigationCursorState& State, IRewindDebugger* Debugger, TArray<FString>& OutLines) const
	{
		const UNavigationRewindSettings* const Settings = GetDefault<UNavigationRewindSettings>();
		const UWorld* const World = Rendering ? Rendering->GetWorld() : nullptr;
		const uint64 SelectedNavDataId = Model->SelectedObjectId.GetMainId();
		const uint64 SavedSelection = Settings->SelectedNavmeshId;
		const UWorld* const DisplayWorld = Debugger ? Debugger->GetWorldToVisualize() : nullptr;
		const FString ComponentPath = Rendering ? Rendering->GetPathName() : FString();
		const FString WorldPath = World ? World->GetPathName() : FString();
		const FString DisplayWorldPath = DisplayWorld ? DisplayWorld->GetPathName() : FString();
		const bool bRenderTimeKnown = Rendering && LastCursorTime != -DBL_MAX;
		OutLines.Add(FString::Printf(
				TEXT("NavigationDrawState requested_time=%.6f actual_time=%.6f state_time=%.6f ")
			TEXT("render_time_known=%d render_time=%.6f component_present=%d component=\"%s\" ")
			TEXT("render_component_world_path=\"%s\" registered=%d tearing_down=%d rendering_destination_path=\"%s\" ")
			TEXT("rendering_destination_tearing_down=%d selected=%llu navigation_world=%llu legacy_saved_selection=%llu ")
			TEXT("opacity=%g overlays=%d render_alpha=%u render_selected=%llu render_model_world=%llu ")
			TEXT("render_model_revision=%llu model_revision=%llu"),
			RequestedTime, ActualTime, State.Time, bRenderTimeKnown, bRenderTimeKnown ? LastCursorTime : 0.,
			Rendering.IsValid(), *ComponentPath, *WorldPath, Rendering && Rendering->IsRegistered(),
			World && World->bIsTearingDown, *DisplayWorldPath, DisplayWorld && DisplayWorld->bIsTearingDown,
			SelectedNavDataId, Model->SelectedWorldId, SavedSelection,
			Settings->OverlayOpacity, Settings->Overlays,
			Rendering ? static_cast<uint32>(Rendering->GetDrawAlpha()) : 0u,
			LastSelection.GetMainId(), LastWorldId, LastPathfindingRevision, Model->Revision));
		constexpr int32 MeshLimit = 16;
		int32 MeshSamples = 0;
		const bool bSavedSelectionExists = SavedSelection != 0
			&& Model->HasMesh(RewindDebugger::FObjectId(SavedSelection));
		const TArray<uint64>& WorldMeshes = Model->GetEligibleMeshIds();
		const FNavigationWorldSelectionResult& Selection = Model->GetWorldSelection();
		for (const FNavigationRecordedMesh& Mesh : Model->Meshes)
		{
			const uint64 MeshId = Mesh.ObjectId.GetMainId();
			const bool bDisplayAccepted = Debugger && Debugger->ShouldDisplayWorld(Mesh.WorldId);
			const bool bEligible = Model->IsMeshEligible(MeshId);

			if (MeshSamples < MeshLimit)
			{
				++MeshSamples;
				OutLines.Add(FString::Printf(
				TEXT("NavigationDisplayMesh mesh=%llu world=%llu native_world_accepted=%d ")
					TEXT("navigation_world_accepted=%d eligible=%d selected=%d name=\"%s\""),
					MeshId, Mesh.WorldId, bDisplayAccepted, Mesh.WorldId == Selection.WorldId,
					bEligible, Mesh.ObjectId == Model->SelectedObjectId, *Mesh.Name));
			}
		}

		const FNavigationRecordedMesh* const SelectedMesh = Model->FindMesh(Model->SelectedObjectId);
		const FString SelectedName = SelectedMesh ? SelectedMesh->Name : FString();
		OutLines.Add(FString::Printf(
				TEXT("NavigationDrawSelection native_selected_world_provider_known=%d native_selected_world=%llu navigation_world=%llu ")
			TEXT("native_selection_private_validity=unavailable_plugin_only native_role=%s reason=%s ")
			TEXT("generation=%llu candidate_revision=%llu selection_revision=%llu eligible_revision=%llu ")
			TEXT("selected=%llu selected_exists=%d selected_world=%llu selected_name=\"%s\" ")
			TEXT("legacy_saved_selection=%llu legacy_saved_selection_exists=%d saved_selection_restore_enabled=0 world_eligible_meshes=%d ")
			TEXT("mesh_samples=%d total_meshes=%d mesh_limit=%d"),
			Selection.Native.bProviderKnown, Selection.Native.WorldId, Selection.WorldId,
			LexToString(Selection.Native.Role), LexToString(Selection.Reason), Selection.Generation,
			Model->WorldCandidateRevision, Model->WorldSelectionRevision, Model->EligibleMeshesRevision, SelectedNavDataId,
			SelectedMesh != nullptr, SelectedMesh ? SelectedMesh->WorldId : 0, *SelectedName,
			SavedSelection, bSavedSelectionExists, WorldMeshes.Num(), MeshSamples,
			Model->Meshes.Num(), MeshLimit));
		TArray<FString> Lines;
		const TSharedPtr<SNavigationDetails> Details = Model->DetailsWidget.Pin();
		if (Details)
		{
			Details->CollectDiagnostics(true, Lines);
		}
		else
		{
			Lines.Add(TEXT("NavigationDetailsWidget instantiated=0"));
		}

		const TArray<FNavigationWorldCandidate>& Candidates = Model->GetWorldCandidates();
		for (int32 CandidateIndex = 0; CandidateIndex < FMath::Min(Candidates.Num(), MeshLimit); ++CandidateIndex)
		{
			const FNavigationWorldCandidate& Candidate = Candidates[CandidateIndex];
			OutLines.Add(FString::Printf(
				TEXT("NavigationWorldCandidate world=%llu role=%s name=\"%s\""),
				Candidate.WorldId, LexToString(Candidate.Role), *Candidate.Name));
		}

		if (Rendering)
		{
			Rendering->CollectDiagnostics(State, SelectedNavDataId, WorldMeshes,
				*Settings, true, Lines);
		}

		if (Overlay)
		{
			Overlay->CollectDiagnostics(true, Lines);
		}
		else
		{
			OutLines.Add(FString::Printf(
				TEXT("NavigationViewportWidget instantiated=0 attached=0 closed=%d"), bClosed));
		}
		FNavigationObjectResolver::CollectDiagnostics(Lines);

		// Only registered components are hidden, so a hidden one was registered before.
		constexpr int32 NavMeshLimit = 32;
		int32 NavMeshes = 0;
		int32 HiddenNavMeshes = 0;
		ForEachEditorNavMesh([this, &Lines, &NavMeshes, &HiddenNavMeshes, NavMeshLimit](ARecastNavMesh& NavMesh)
		{
			UPrimitiveComponent* const Component = NavMesh.RenderingComp;
			const bool bHidden = Component && HiddenNavMeshDrawing.Contains(TWeakObjectPtr<UPrimitiveComponent>(Component));
			const bool bRegistered = Component && Component->IsRegistered();
			HiddenNavMeshes += bHidden ? 1 : 0;
			if (NavMeshes++ < NavMeshLimit)
			{
				Lines.Add(FString::Printf(
					TEXT("NavigationHiddenNavMesh name=\"%s\" class=%s world=\"%s\" component=\"%s\" hidden=%d ")
					TEXT("registered_before=%d registered_now=%d"),
					*NavMesh.GetName(), *NavMesh.GetClass()->GetName(), *GetPathNameSafe(NavMesh.GetWorld()),
					*GetNameSafe(Component), bHidden, bHidden || bRegistered, bRegistered));
			}
		});
		Lines.Add(FString::Printf(
			TEXT("NavigationHiddenNavMeshes overlay_hides=%d navmeshes=%d hidden=%d tracked=%d limit=%d"),
			(Settings->Overlays & 16) != 0, NavMeshes, HiddenNavMeshes, HiddenNavMeshDrawing.Num(), NavMeshLimit));

		for (const FString& Line : Lines)
		{
			OutLines.Add(FString::Printf(
				TEXT("%s"), *Line));
		}
	}

	/** While closed, the viewport shows no navigation drawing or controls; recording and settings stay as they are. */
	void SetClosed(bool bInClosed)
	{
		bClosed = bInClosed;
		if (bClosed)
		{
			FNavigationObjectResolver::CancelPendingFocus();
			bViewportInspectionRequested = false;
			bHadConsumer = false;
			ClearRendering();
		}
	}

private:
	friend class FNavigationConsumerRefreshTest;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNavigationExtensionUpdatePerfTest;
	friend class FNavigationSessionSwitchStaleSelectionTest;
	friend class FNavigationPathfindingClickPathCommand;
#endif

	void SetViewportVisibility(bool bVisible, const char* Reason, const RewindDebugger::FRewindDebuggerTrack* Track = nullptr)
	{
		if (bViewportVisible != bVisible)
		{
			bViewportVisible = bVisible;
			const FString TrackName = Track ? Track->GetName().ToString() : FString();
			UE_LOGF(LogNavigationRewind, Verbose,
				"NavigationViewportVisibility visible=%d reason=%s selected_track=\"%ls\" selected_object=%llu",
				bVisible, Reason, *TrackName, Track ? Track->GetUObjectId() : uint64(0));
		}
	}

	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
	{
		if (UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
		{
			const FString WorldPath = World ? World->GetPathName() : FString();
			UE_LOGF(LogNavigationRewind, Verbose,
				"NavigationCleanup enter world=\"%ls\" session_ended=%d cleanup_resources=%d "
				"owns_component=%d",
				*WorldPath, bSessionEnded, bCleanupResources, Rendering && Rendering->GetOuter() == World);
		}

		// The world's navmesh drawing goes away with it; restoring it would register into a world being cleaned up.
		HiddenNavMeshDrawing.RemoveAll([World](const TWeakObjectPtr<UPrimitiveComponent>& Component)
		{
			return !Component.IsValid() || Component->GetWorld() == World;
		});
		if (Rendering && Rendering->GetOuter() == World)
		{
			FNavigationObjectResolver::CancelPendingFocus();
			// An analysis session can outlive PIE, so release its world before reference validation.
			ClearRendering();
		}

		UE_LOGF(LogNavigationRewind, Verbose,
			"NavigationCleanup exit component_present=%d", Rendering.IsValid());
	}

	void UpdateViewportOverlay()
	{
		FLevelEditorModule* const LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<SLevelViewport> Viewport = LevelEditor ? LevelEditor->GetFirstActiveLevelViewport() : nullptr;
		if (Viewport == OverlayViewport.Pin())
		{
			return;
		}
		ClearViewportOverlay();
		if (Viewport)
		{
			Overlay = SNew(SNavigationViewportOverlay).Model(Model).Viewport(Viewport);
			Viewport->AddOverlayWidget(Overlay.ToSharedRef());
			OverlayViewport = Viewport;
		}
	}

	void ClearViewportOverlay()
	{
		const TSharedPtr<SLevelViewport> Viewport = OverlayViewport.Pin();
		if (Overlay)
		{
			Overlay->Deactivate();
		}
		if (Viewport && Overlay)
		{
			Viewport->RemoveOverlayWidget(Overlay.ToSharedRef());
		}
		Overlay.Reset();
		OverlayViewport.Reset();
	}

	/**
	 * Hides the editor's own navmesh drawing in the editor and PIE worlds while the Rewind view draws polygons, and
	 * restores exactly the components it hid. Unregistering the transient rendering component removes its proxy and
	 * its on-screen text without touching the Navigation show flag or dirtying the actor; hiding it would leave the
	 * text registered.
	 */
	void SetEditorNavMeshDrawingHidden(bool bHidden, uint64 MeshesRevision = 0)
	{
		// Visiting every navmesh actor is only needed when the value or the set of navmeshes changed.
		if (bHidden == bHideLiveNavMeshDrawing && (!bHidden || MeshesRevision == HiddenMeshesRevision))
		{
			return;
		}

		bHideLiveNavMeshDrawing = bHidden;
		HiddenMeshesRevision = MeshesRevision;
		if (!bHidden)
		{
			const TArray<TWeakObjectPtr<UPrimitiveComponent>> Hidden = MoveTemp(HiddenNavMeshDrawing);
			HiddenNavMeshDrawing.Reset();
			for (const TWeakObjectPtr<UPrimitiveComponent>& WeakComponent : Hidden)
			{
				UPrimitiveComponent* const Component = WeakComponent.Get();
				const ARecastNavMesh* const NavMesh = Component ? Cast<ARecastNavMesh>(Component->GetOwner()) : nullptr;
				const UWorld* const World = NavMesh ? NavMesh->GetWorld() : nullptr;
				if (World && !World->bIsTearingDown && !IsEngineExitRequested() && IsValid(NavMesh)
					&& NavMesh->RenderingComp == Component && !Component->IsRegistered())
				{
					Component->RegisterComponent();
				}
			}

			return;
		}

		ForEachEditorNavMesh([this](ARecastNavMesh& NavMesh)
		{
			UPrimitiveComponent* const Component = NavMesh.RenderingComp;
			if (Component && Component->IsRegistered())
			{
				Component->UnregisterComponent();
				HiddenNavMeshDrawing.AddUnique(Component);
			}
		});
	}

	/** Visits every navmesh, of any ARecastNavMesh class, in the editor and PIE worlds. */
	static void ForEachEditorNavMesh(TFunctionRef<void(ARecastNavMesh&)> Visit)
	{
		if (!GEngine)
		{
			return;
		}

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* const World = Context.World();
			if (!World || World->bIsTearingDown
				|| (Context.WorldType != EWorldType::Editor && Context.WorldType != EWorldType::PIE))
			{
				continue;
			}

			for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
			{
				Visit(**It);
			}
		}
	}

	void ClearRendering()
	{
		SetViewportVisibility(false, "cleared");
		const bool bLogClear = UE_LOG_ACTIVE(LogNavigationRewind, Verbose) && (Rendering || Overlay);
		if (bLogClear)
		{
			UE_LOGF(LogNavigationRewind, Verbose,
				"NavigationRendering clear_enter component_present=%d", Rendering.IsValid());
		}

		ClearViewportOverlay();
		ReleaseRendering();
		if (bLogClear)
		{
			UE_LOGF(LogNavigationRewind, Verbose, "NavigationRendering clear_exit");
		}
	}

	/** Destroys the drawing component and gives the live navmesh drawing back; the overlay stays. */
	void ReleaseRendering()
	{
		SetEditorNavMeshDrawingHidden(false);
		if (Rendering)
		{
			if (UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
			{
				const UWorld* const World = Rendering->GetWorld();
				const FString WorldPath = World ? World->GetPathName() : FString();
				UE_LOGF(LogNavigationRewind, Verbose,
					"NavigationRendering release_enter component=\"%ls\" world=\"%ls\" "
					"registered=%d tearing_down=%d",
					*Rendering->GetPathName(), *WorldPath, Rendering->IsRegistered(),
					World && World->bIsTearingDown);
			}

			Rendering->DestroyComponent();
			UE_LOGF(LogNavigationRewind, Verbose, "NavigationRendering destroy_exit");
			Rendering.Reset();
			if (HighlightRendering)
			{
				HighlightRendering->DestroyComponent();
				HighlightRendering.Reset();
			}
			UE_LOGF(LogNavigationRewind, Verbose, "NavigationRendering release_exit");
		}

		LastCursorTime = -DBL_MAX;
		LastBodyTime = -DBL_MAX;
		CursorStateCache = FNavigationViewportStateCache();
	}

	/** The recorded tile size of the drawn navmesh, in centimeters; the drawing follows the camera in cells of this size. */
	double GetDrawCellSize() const
	{
		return FNavigationDrawRange::GetCellSize(DrawCellSizeFromMesh);
	}

	TSharedRef<FNavigationEventReadModel> Model;
	float RefreshDelay = 0.f;
	FDelegateHandle WorldCleanupHandle;
	FDelegateHandle ForegroundHandle;
	FDelegateHandle ActiveTabHandle;
	TWeakPtr<SDockTab> DetailsTab;
	TWeakPtr<SDockTab> TimelineTab;
	double LastModelCursorTime = -DBL_MAX;
	double LastBodyTime = -DBL_MAX;
	bool bTabsPresent = false;
	bool bHadConsumer = false;
	bool bViewportInspectionRequested = false;
	bool bFinalRefreshPending = false;
	bool bWasAnalysisLive = false;
	bool bLastModelCurrent = false;
	TStrongObjectPtr<UNavigationRewindRenderingComponent> Rendering;
	/** Draws only the hover and pointer outlines, so moving the mouse or camera never rebuilds the whole drawing. */
	TStrongObjectPtr<UNavigationRewindRenderingComponent> HighlightRendering;
	TSharedPtr<SNavigationViewportOverlay> Overlay;
	TWeakPtr<SLevelViewport> OverlayViewport;
	double LastCursorTime = -DBL_MAX;
	FNavigationViewportStateCache CursorStateCache;
	uint64 LastRevision = MAX_uint64;
	uint64 LastPathfindingSelection = MAX_uint64;
	double LastDrawDistance = -1.;
	double LastDrawCellSize = -1.;
	FIntPoint LastDrawCameraCell = FIntPoint::ZeroValue;
	int32 LastDrawCameraZCell = 0;
	uint64 LastPathfindingRevision = MAX_uint64;
	uint64 LastPathfindingTargetRevision = MAX_uint64;
	RewindDebugger::FObjectId LastSelection;
	uint64 LastWorldId = 0;
	uint64 LastEligibleMeshesRevision = MAX_uint64;
	FString LastSource;
	FNavigationLinkKey LastHoveredLink;
	FNavigationPolygonKey LastHoveredPolygon;
	bool bLastHoverPinned = false;
	FNavigationPolygonKey LastPointerPolygon;
	FNavigationLinkKey LastPointerLink;
	TArray<TWeakObjectPtr<UPrimitiveComponent>> HiddenNavMeshDrawing;
	bool bHideLiveNavMeshDrawing = false;
	uint64 HiddenMeshesRevision = 0;
	/** The tile size of the drawn navmesh as of the last rebuild; zero while none is recorded. */
	double DrawCellSizeFromMesh = 0.;
	bool bClosed = false;
	bool bViewportVisible = false;
};

static int32 GRegisterNavigationAnalyzerAtStartup = 1;
static FAutoConsoleVariableRef CVarRegisterNavigationAnalyzerAtStartup(
	TEXT("ai.debug.nav.Rewind.RegisterAnalyzerAtStartup"), GRegisterNavigationAnalyzerAtStartup,
	TEXT("Register the navigation analyzer before engine initialization. Zero defers registration."), ECVF_ReadOnly);

class FNavigationRewindDebuggerModule final : public IModuleInterface, public UE::Navigation::Rewind::Api::INavigationInsightsHost
{
public:
	virtual void StartupModule() override
	{
		const bool bRegisterAtStartup = GRegisterNavigationAnalyzerAtStartup != 0;
		if (bRegisterAtStartup)
		{
			TilesTraceModule = MakeUnique<FNavigationTilesTraceModule>();
			IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, TilesTraceModule.Get());
		}
		UE_LOGF(LogNavigationRewind, Verbose, "NavigationStartup analyzer_early=%d engine_ready=%d editor=%d commandlet=%d",
			bRegisterAtStartup, GEngine != nullptr, GIsEditor, IsRunningCommandlet());
		if (GEngine)
		{
			InitializeDebugger();
		}
		else
		{
			PostEngineInitHandle = FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FNavigationRewindDebuggerModule::InitializeDebugger);
		}
	}

	// TraceServices retains raw analyzer-module pointers for the process lifetime.
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}
	virtual bool SupportsAutomaticShutdown() override
	{
		return false;
	}

	void InitializeDebugger()
	{
		if (!TilesTraceModule)
		{
			TilesTraceModule = MakeUnique<FNavigationTilesTraceModule>();
			IModularFeatures::Get().RegisterModularFeature(TraceServices::ModuleFeatureName, TilesTraceModule.Get());
		}
		FNavigationRecordingControl::Initialize();
		Model = MakeShared<FNavigationEventReadModel>();
		SettingsChangedHandle = GetMutableDefault<UNavigationRewindSettings>()->OnSettingChanged().AddLambda(
			[ReadModel = Model.ToSharedRef()](UObject* SettingsObject, FPropertyChangedEvent& PropertyChangedEvent)
			{
				++ReadModel->Revision;
			});
		Extension = MakeUnique<FNavigationRewindDebuggerExtension>(Model.ToSharedRef());
		TrackCreator = MakeUnique<FNavigationTrackCreator>(Model.ToSharedRef());
		OwnerTrackCreator = MakeUnique<FNavigationPathfindingOwnerTrackCreator>(Model.ToSharedRef());
		DetailsTrackCreator = MakeUnique<FNavigationObjectDetailsTrackCreator>(Model.ToSharedRef());
		Toolbar = MakeUnique<FNavigationRewindToolbar>(Model.ToSharedRef());
		// Without automatic shutdown this module is destroyed after the systems these objects unregister from.
		EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FNavigationRewindDebuggerModule::ReleaseDebugger);
		IModularFeatures& Features = IModularFeatures::Get();
		Features.RegisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, Extension.Get());
		Features.RegisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, TrackCreator.Get());
		Features.RegisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, OwnerTrackCreator.Get());
		Features.RegisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, DetailsTrackCreator.Get());
		UE::Navigation::Rewind::Api::SetHost(this);
		ToolsetRegistration.Emplace(UNavigationInsightsLibrary::StaticClass());
		CallbackCommand = MakeUnique<FAutoConsoleCommand>(TEXT("NavigationRewind.CallbackSamples"),
			TEXT("Arm 0-64 verbose entry/exit samples per callback; 0 disables sampling."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Arguments)
			{
				int32 SampleLimit = 0;
				if (Arguments.Num() != 1 || !LexTryParseString(SampleLimit, *Arguments[0]))
				{
					UE_LOGF(LogNavigationRewind, Warning, "NavigationCallbacks invalid_sample_limit=1");
					return;
				}

				FNavigationRewindCallbackScope::SetSampleLimit(SampleLimit);
			}));
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::GetOnPostEngineInit().Remove(PostEngineInitHandle);
		ReleaseDebugger();
		IModularFeatures& Features = IModularFeatures::Get();
		Features.UnregisterModularFeature(TraceServices::ModuleFeatureName, TilesTraceModule.Get());
		TilesTraceModule.Reset();
	}

	// Everything InitializeDebugger made except the analyzer, which TraceServices may still point at.
	void ReleaseDebugger()
	{
		FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
		if (!Model)
		{
			return;
		}
		GetMutableDefault<UNavigationRewindSettings>()->OnSettingChanged().Remove(SettingsChangedHandle);
		FNavigationRewindCallbackScope CallbackScope(
			FNavigationRewindCallbackScope::ECallback::ModuleShutdown);
		FNavigationObjectResolver::CancelPendingFocus();
		FNavigationRecordingControl::Shutdown();
		ToolsetRegistration.Reset();
		UE::Navigation::Rewind::Api::SetHost(nullptr);
		CallbackCommand.Reset();
		IModularFeatures& Features = IModularFeatures::Get();
		Features.UnregisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, TrackCreator.Get());
		Features.UnregisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, OwnerTrackCreator.Get());
		Features.UnregisterModularFeature(
			RewindDebugger::IRewindDebuggerTrackCreator::ModularFeatureName, DetailsTrackCreator.Get());
		Features.UnregisterModularFeature(IRewindDebuggerExtension::ModularFeatureName, Extension.Get());
		TrackCreator.Reset();
		OwnerTrackCreator.Reset();
		DetailsTrackCreator.Reset();
		Toolbar.Reset();
		Extension.Reset();
		Model->Reset();
		Model.Reset();
	}

private:
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle EnginePreExitHandle;
	FDelegateHandle SettingsChangedHandle;

#if WITH_DEV_AUTOMATION_TESTS
	friend class FNavigationPathfindingClickPathCommand;
#endif

	// INavigationInsightsHost
	virtual FNavigationEventReadModel& GetModel() override
	{
		return *Model;
	}

	virtual void RefreshModel(IRewindDebugger* Debugger) override
	{
		Extension->RefreshModel(Debugger);
	}

	virtual void OpenViews() override
	{
		Extension->SetClosed(false);
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<FTabManager> TabManager = LevelEditor.GetLevelEditorTabManager();
		if (TabManager)
		{
			TabManager->TryInvokeTab(FName("RewindDebugger2"));
			TabManager->TryInvokeTab(FName("RewindDebuggerDetails2"));
		}
	}

	virtual void CloseViews() override
	{
		Extension->SetClosed(true);
	}

	virtual SNavigationViewportOverlay* PrepareOverlay(IRewindDebugger* Debugger) override
	{
		Extension->SetClosed(false);
		Extension->RequestViewportInspection(true);
		Extension->Update(0.f, Debugger);
		return Extension->GetOverlay();
	}

	virtual bool InspectPathfindItem(const FNavigationPathfindingTarget& Target, int32 CardTab) override
	{
		Extension->RequestViewportInspection(true);
		return Extension->InspectPathfinding(Target, static_cast<SNavigationViewportOverlay::ECardTab>(CardTab));
	}

	virtual void RequestViewportInspection(bool bRequested) override
	{
		Extension->RequestViewportInspection(bRequested);
	}

	TSharedPtr<FNavigationEventReadModel> Model;
	TUniquePtr<FNavigationRewindDebuggerExtension> Extension;
	TUniquePtr<FNavigationTrackCreator> TrackCreator;
	TUniquePtr<FNavigationPathfindingOwnerTrackCreator> OwnerTrackCreator;
	TUniquePtr<FNavigationObjectDetailsTrackCreator> DetailsTrackCreator;
	TUniquePtr<FNavigationRewindToolbar> Toolbar;
	TUniquePtr<FNavigationTilesTraceModule> TilesTraceModule;
	TUniquePtr<FAutoConsoleCommand> CallbackCommand;

	/** Lists the UNavigationInsightsLibrary functions as agent tools while a toolset registrar is loaded. */
	TOptional<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
};

IMPLEMENT_MODULE(FNavigationRewindDebuggerModule, NavigationRewindDebugger)

#undef LOCTEXT_NAMESPACE

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationRewindDebuggerModuleTests.inl"
#endif

