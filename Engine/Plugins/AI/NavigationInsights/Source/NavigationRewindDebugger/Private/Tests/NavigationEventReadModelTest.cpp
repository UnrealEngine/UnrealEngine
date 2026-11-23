// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavigationEventReadModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Common/ProviderLock.h"
#include "Containers/ArrayView.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "NavigationRewindSettings.h"
#include "NavigationTilesTrace.h"
#include "SNavigationDetails.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/DataStream.h"
#include "TraceServices/AnalyzerFactories.h"
#include "TraceServices/AnalysisService.h"
#include "TraceServices/ITraceServicesModule.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

namespace UE::Navigation::Rewind::Tests
{
	/** Ends at once, so an analysis session stands for a recording without trace data. */
	class FEmptyTraceStream : public UE::Trace::IInDataStream
	{
	public:
		virtual int32 Read(void* Data, uint32 Size) override
		{
			return 0;
		}
	};

	static FNavigationStateEvent MakeRowEvent(uint64 NavDataId, double Time, const TCHAR* Message)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = NavDataId;
		Event.Time = Time;
		Event.Message = Message;
		return Event;
	}

	/** The state model only keeps a dirty request that has bounds. */
	static FNavigationStateEvent MakeDirtyEvent(uint64 NavDataId, double Time, const TCHAR* Source)
	{
		return MakeRowEvent(NavDataId, Time, *FString::Printf(
			TEXT("Dirty: source=%s min_x=0 min_y=0 min_z=3 max_x=10 max_y=10 max_z=4"), Source));
	}

	static FNavigationStateEvent MakeMetricsEvent(uint64 NavDataId, double Time, TConstArrayView<double> Values)
	{
		FNavigationStateEvent Event;
		Event.NavDataId = NavDataId;
		Event.Time = Time;
		Event.Metrics.Append(Values.GetData(), Values.Num());
		return Event;
	}

	static void AppendToProvider(FNavigationTilesProvider& Provider, FNavigationStateEvent Event)
	{
		TraceServices::FProviderEditScopeLock Edit(Provider);
		Provider.Append(MoveTemp(Event));
	}

	/** Reads like FNavigationEventReadModel::Refresh: the cursor hands each provider event to the model once. */
	static uint64 ReadNewEvents(const FNavigationTilesProvider& Provider, uint64& Cursor, FNavigationEventReadModel& Model)
	{
		uint64 Visits = 0;
		TraceServices::FProviderReadScopeLock Read(Provider);
		Provider.ReadEvents(Cursor, [&Model, &Visits](const FNavigationStateEvent& Event)
		{
			++Visits;
			Model.AppendNavigationEvent(Event);
		});
		return Visits;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRewindGroupingTest,
	"System.Navigation.Insights.Rewind.ReadModel.GroupingAndFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRewindGroupingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const RewindDebugger::FObjectId MeshA(101);
	const RewindDebugger::FObjectId MeshB(102);
	const RewindDebugger::FObjectId RemovedMesh(103);
	Model.AddMesh({MeshA, 1, TEXT("SmallAgent")});
	Model.AddMesh({MeshB, 1, TEXT("LargeAgent")});
	Model.AddMesh({RemovedMesh, 2, TEXT("RemovedMesh")});
	Model.AddMesh({MeshA, 1, TEXT("SmallAgent")});
	TestEqual(TEXT("Registry retains three identities including removed mesh"), Model.Meshes.Num(), 3);
	Model.AppendNavigationEvent(MakeRowEvent(101, 5., TEXT("Dirty: source=\"moving wall\"")));
	const TCHAR* const IssueRow = TEXT("Issue: id=1 active=1 message=\"Queue is growing\"");
	Model.AppendNavigationEvent(MakeRowEvent(102, 6., IssueRow));
	Model.AppendNavigationEvent(MakeRowEvent(103, 7., IssueRow));
	Model.AppendNavigationEvent(MakeRowEvent(999, 8., IssueRow));
	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(1, RewindDebugger::FObjectId(), NAME_None, FString(), Rows);
	TestEqual(TEXT("All meshes in one world produce two rows"), Rows.Num(), 2);
	Model.FilterEvents(1, MeshA, NAME_None, TEXT("MOVING WALL"), Rows);
	TestEqual(TEXT("Mesh and case-insensitive text filters combine"), Rows.Num(), 1);
	if (!Rows.IsEmpty())
	{
		TestEqual(TEXT("Scrub uses recorded elapsed time"), Rows[0]->RecordingTime, 5.);
	}

	Model.FilterEvents(1, MeshA, FName("Issue"), FString(), Rows);
	TestTrue(TEXT("Negative category control produces no rows"), Rows.IsEmpty());
	Model.FilterEvents(2, RemovedMesh, FName("Issue"), FString(), Rows);
	TestEqual(TEXT("Removed recorded mesh remains selectable"), Rows.Num(), 1);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRewindHistogramTest,
	"System.Navigation.Insights.Rewind.ReadModel.HistogramOnlyAndReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRewindHistogramTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const RewindDebugger::FObjectId MeshId(201);
	Model.AddMesh({MeshId, 1, TEXT("HistogramOnlyMesh")});
	const double Values[] = {23.};
	static_assert(UE_ARRAY_COUNT(Values) == UE::Navigation::HistogramMetricCount);
	Model.AppendNavigationEvent(MakeMetricsEvent(201, 5., Values));
	const double NonFiniteValues[] = {std::numeric_limits<double>::quiet_NaN()};
	Model.AppendNavigationEvent(MakeMetricsEvent(201, 6., NonFiniteValues));
	TestTrue(TEXT("Histogram-only entries need no text row"), Model.Events.IsEmpty());
	TestEqual(TEXT("Only finite metric values become numeric samples"), Model.Samples.Num(), 1);
	for (int32 MetricIndex = 0; MetricIndex < UE::Navigation::HistogramMetricCount; ++MetricIndex)
	{
		if (Model.Samples.IsValidIndex(MetricIndex))
		{
			const FNavigationMetricSample& Sample = Model.Samples[MetricIndex];
			TestEqual(TEXT("Histogram value is not parsed or rescaled"), Sample.Value, Values[MetricIndex]);
			TestTrue(TEXT("Sample keeps its metric order"),
				Sample.Metric == static_cast<ENavigationHistogramMetric>(MetricIndex));
			TestEqual(TEXT("Scrub preserves recording clock"), Sample.RecordingTime, 5.);
		}
	}

	Model.AppendNavigationEvent(MakeRowEvent(201, 6., TEXT("Info: name=Mesh")));
	const TWeakPtr<FNavigationEventRow> WeakRow = Model.Events[0];
	Model.Reset();
	TestTrue(TEXT("Session close clears registry"), Model.Meshes.IsEmpty());
	TestTrue(TEXT("Session close clears samples"), Model.Samples.IsEmpty());
	TestFalse(TEXT("Session close releases owned row values"), WeakRow.IsValid());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRewindLateEntryTest,
	"System.Navigation.Insights.Rewind.ReadModel.LateEntriesAndRegistryCorrection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRewindLateEntryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const RewindDebugger::FObjectId MeshId(301);
	Model.AddMesh({MeshId, 0, TEXT("Unresolved")});
	const uint64 PreviousRegistryRevision = Model.RegistryRevision;
	Model.AddMesh({MeshId, 7, TEXT("ResolvedMesh")});
	TestEqual(TEXT("Correction retains one identity"), Model.Meshes.Num(), 1);
	TestTrue(TEXT("Correction invalidates selector metadata"),
		Model.RegistryRevision > PreviousRegistryRevision);
	TestEqual(TEXT("Corrected world is retained"), Model.Meshes[0].WorldId, uint64(7));
	TestEqual(TEXT("Corrected name is retained"), Model.Meshes[0].Name, FString(TEXT("ResolvedMesh")));
	FNavigationTilesProvider Provider;
	uint64 Cursor = 0;
	const TCHAR* const Row = TEXT("Dirty: source=Chunked");
	AppendToProvider(Provider, MakeRowEvent(301, 20., Row));
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Initial provider entry consumed"), Model.Events.Num(), 1);
	AppendToProvider(Provider, MakeRowEvent(301, 10., Row));
	AppendToProvider(Provider, MakeRowEvent(301, 20., Row));
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Late and equal timestamps are each consumed"), Model.Events.Num(), 3);
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Unchanged provider is not decoded twice"), Model.Events.Num(), 3);
	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(7, MeshId, NAME_None, FString(), Rows);
	TestEqual(TEXT("Corrected mesh remains filterable with all late entries"), Rows.Num(), 3);
	if (Rows.Num() == 3)
	{
		TestEqual(TEXT("Late event sorts first by recording time"), Rows[0]->RecordingTime, 10.);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRewindDroppedRecordsTest,
	"System.Navigation.Insights.Rewind.ReadModel.DroppedRecordsAtCursor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRewindDroppedRecordsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const RewindDebugger::FObjectId MeshA(401);
	const RewindDebugger::FObjectId MeshB(402);
	Model.AddMesh({MeshA, 1, TEXT("MeshA")});
	Model.AddMesh({MeshB, 1, TEXT("MeshB")});
	const auto AppendDropped = [&Model](uint64 NavDataId, double Time, double Value)
	{
		TArray<double> Values;
		Values.SetNumZeroed(UE::Navigation::HistogramMetricCount);
		Values[static_cast<int32>(ENavigationHistogramMetric::DroppedRecords)] = Value;
		Model.AppendNavigationEvent(MakeMetricsEvent(NavDataId, Time, Values));
	};
	AppendDropped(401, 20., 5.);
	AppendDropped(402, 20., 7.);
	AppendDropped(401, 10., 2.);
	AppendDropped(402, 30., 100.);
	TestEqual(TEXT("All meshes sum latest eligible per-mesh counters"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 20.), 12.);
	TestEqual(TEXT("Older appended sample cannot replace newer sample"),
		Model.GetDroppedRecordsAt(1, MeshA, 20.), 5.);
	TestEqual(TEXT("Future samples are excluded"), Model.GetDroppedRecordsAt(1, MeshB, 15.), 0.);
	TestEqual(TEXT("Other world is excluded"),
		Model.GetDroppedRecordsAt(2, RewindDebugger::FObjectId(), 20.), 0.);
	TestEqual(TEXT("Backward scrub selects earlier counter"),
		Model.GetDroppedRecordsAt(1, MeshA, 15.), 2.);
	Model.AppendNavigationEvent(MakeRowEvent(401, 1000., TEXT("Info: name=MeshA")));
	Model.UpdateHistoryRetention(1.);
	TestEqual(TEXT("A stopped mesh retains its cumulative counter after folding"),
		Model.GetDroppedRecordsAt(1, MeshA, 1000.), 5.);
	TestEqual(TEXT("Folding retains the latest counter for every mesh"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 1000.), 105.);
	TestEqual(TEXT("Only one cumulative baseline per mesh survives the cut"), Model.Samples.Num(), 2);
	AppendDropped(402, 1010., 150.);
	TestEqual(TEXT("A later sample supersedes its folded baseline"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 1010.), 155.);
	Model.AppendNavigationEvent(MakeRowEvent(401, 2000., TEXT("Info: name=MeshA")));
	Model.UpdateHistoryRetention(1.);
	TestEqual(TEXT("Repeated folds preserve stopped and updated mesh counters"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 2000.), 155.);
	TestEqual(TEXT("Repeated folds keep one baseline per mesh"), Model.Samples.Num(), 2);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationRecordedWorldSelectionTest,
	"System.Navigation.Insights.Rewind.WorldSelection.HierarchyAndStaleGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationRecordedWorldSelectionTest::RunTest(const FString& Parameters)
{
	const FNavigationNativeWorldObservation Native{10, ENavigationRecordedWorldRole::Client, true};
	TArray<FNavigationWorldCandidate> Candidates = {
		{20, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer},
		{30, TEXT("Client"), ENavigationRecordedWorldRole::Client}};
	FNavigationWorldSelectionResult Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestEqual(TEXT("A unique server wins even with a client candidate"), Result.WorldId, uint64(20));
	TestTrue(TEXT("Server fallback has the server reason"), Result.Reason == ENavigationWorldSelectionReason::ServerFallback);
	Candidates[1].Role = ENavigationRecordedWorldRole::Unknown;
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestEqual(TEXT("An unknown-role candidate prevents an unproven server fallback"), Result.WorldId, Native.WorldId);
	TestTrue(TEXT("An unknown-role candidate waits for metadata"), Result.Reason == ENavigationWorldSelectionReason::Unknown);
	Candidates.Add({10, TEXT("NativeClient"), ENavigationRecordedWorldRole::Client});
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestTrue(TEXT("Native data still wins when another role is unknown"), Result.Reason == ENavigationWorldSelectionReason::Native);
	Candidates.Pop();
	Candidates.Pop();
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestEqual(TEXT("A sole server also wins"), Result.WorldId, uint64(20));
	Candidates.Add({40, TEXT("Server"), ENavigationRecordedWorldRole::ListenServer});
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestEqual(TEXT("Two servers keep native choice"), Result.WorldId, uint64(10));
	TestTrue(TEXT("Two servers are ambiguous"), Result.Reason == ENavigationWorldSelectionReason::Ambiguous);
	TestFalse(TEXT("Ambiguity retains candidate and menu guidance"), Result.Hint.IsEmpty());
	Candidates.Add({10, TEXT("NativeClient"), ENavigationRecordedWorldRole::Client});
	Candidates.Add({50, TEXT("Standalone"), ENavigationRecordedWorldRole::Standalone});
	Result = SelectNavigationWorld(1, 1, Native, Candidates, true);
	TestEqual(TEXT("Native data beats both servers, standalone and unresolved evidence"), Result.WorldId, uint64(10));
	TestTrue(TEXT("Native data retains its reason"), Result.Reason == ENavigationWorldSelectionReason::Native);
	TestFalse(TEXT("Native retains available-world guidance"), Result.Hint.IsEmpty());
	Candidates = {{50, TEXT("Standalone"), ENavigationRecordedWorldRole::Standalone}};
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestEqual(TEXT("A sole standalone world may supply navigation"), Result.WorldId, uint64(50));
	TestTrue(TEXT("Standalone has a distinct reason"), Result.Reason == ENavigationWorldSelectionReason::StandaloneFallback);
	Candidates[0].Role = ENavigationRecordedWorldRole::Unknown;
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestTrue(TEXT("Unknown role requires manual world selection"), Result.Reason == ENavigationWorldSelectionReason::Unknown);
	TestEqual(TEXT("Unknown role retains native identity"), Result.WorldId, Native.WorldId);
	Candidates[0].Role = ENavigationRecordedWorldRole::Client;
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestTrue(TEXT("A sole client is not a fallback"), Result.Reason == ENavigationWorldSelectionReason::Unknown);
	Candidates.Add({60, TEXT("Standalone"), ENavigationRecordedWorldRole::Standalone});
	Result = SelectNavigationWorld(1, 1, Native, Candidates, false);
	TestTrue(TEXT("Several non-server candidates require manual choice"), Result.Reason == ENavigationWorldSelectionReason::Ambiguous);
	Candidates = {{20, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer}};
	Result = SelectNavigationWorld(1, 1, Native, Candidates, true);
	TestTrue(TEXT("Unresolved world mapping prevents an unproven unique fallback"), Result.Reason == ENavigationWorldSelectionReason::Unknown);
	Result = SelectNavigationWorld(1, 1, FNavigationNativeWorldObservation(), Candidates, false);
	TestEqual(TEXT("A unique known server is selected without native metadata"), Result.WorldId, uint64(20));
	Result = SelectNavigationWorld(1, 2, Native, Candidates, false);
	TestTrue(TEXT("Old generation is stale even with reused IDs"), Result.Reason == ENavigationWorldSelectionReason::StaleSession);
	TestEqual(TEXT("Stale result admits no world"), Result.WorldId, uint64(0));
	TestFalse(TEXT("Stale result discards native metadata"), Result.Native.bProviderKnown);
	TestTrue(TEXT("Stale result discards candidate hints"), Result.Hint.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWorldCandidateCacheTest,
	"System.Navigation.Insights.Rewind.ReadModel.WorldEvidenceAndCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWorldCandidateCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const FNavigationNativeWorldObservation Native{1, ENavigationRecordedWorldRole::Client, true};
	Model.SetWorldMetadata({1, TEXT("Native"), ENavigationRecordedWorldRole::Client});
	Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.AddMesh({RewindDebugger::FObjectId(101), 2, TEXT("ServerMesh")});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Traced navigation classes alone are not candidates"), Model.GetWorldCandidates().IsEmpty());
	FNavigationStateEvent Settings;
	Settings.Kind = ENavigationRecordKind::Info;
	Settings.Setting = FName("ai.debug.nav.Tiles.WindowTiles");
	Model.AppendNavigationEvent(Settings);
	Model.AppendNavigationEvent(MakeRowEvent(101, 1., TEXT("Undecoded text")));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Channel settings and undecoded rows are not evidence"), Model.GetWorldCandidates().IsEmpty());
	const TCHAR* const Accepted = TEXT("Info: name=ServerMesh");
	Model.AppendNavigationEvent(MakeRowEvent(101, 2., Accepted));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("An accepted navigation row establishes the server world"), Model.GetWorldSelection().WorldId, uint64(2));
	TestTrue(TEXT("Committed list includes the evidence-bearing mesh"), Model.IsMeshEligible(101));
	const uint64 CandidateRevision = Model.WorldCandidateRevision;
	const uint64 SelectionRevision = Model.WorldSelectionRevision;
	Model.SelectedObjectId = RewindDebugger::FObjectId(101);
	Model.SelectedSource = TEXT("CurrentSource");
	Model.AppendNavigationEvent(MakeRowEvent(101, 3., Accepted));
	FNavigationCursorState Cursor;
	Model.StateModel.ReadAt(1., 1., Cursor);
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Data appends and backward scrubbing do not choose the world again"), Model.WorldSelectionRevision, SelectionRevision);
	Model.AddMesh({RewindDebugger::FObjectId(102), 2, TEXT("SecondServerMesh")});
	Model.AppendNavigationEvent(MakeRowEvent(102, 4., Accepted));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("A second mesh in the same world does not change candidates"), Model.WorldCandidateRevision, CandidateRevision);
	TestEqual(TEXT("A same-world mesh does not choose the world again"), Model.WorldSelectionRevision, SelectionRevision);
	TestEqual(TEXT("The shared list still gains the new mesh"), Model.GetEligibleMeshIds().Num(), 2);
	TestEqual(TEXT("Current-session mesh selection persists"), Model.SelectedObjectId.GetMainId(), uint64(101));
	TestEqual(TEXT("Same-world mesh changes preserve source selection"), Model.SelectedSource, FString(TEXT("CurrentSource")));
	Model.SetWorldMetadata({3, TEXT("OtherServer"), ENavigationRecordedWorldRole::ListenServer});
	Model.AddMesh({RewindDebugger::FObjectId(103), 3, TEXT("OtherMesh")});
	FNavigationStateEvent Removed;
	Removed.NavDataId = 103;
	Removed.Kind = ENavigationRecordKind::Lifecycle;
	Removed.bRemoved = true;
	Model.AppendNavigationEvent(Removed);
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Removed-only server history still causes ambiguity"), Model.GetWorldSelection().Reason == ENavigationWorldSelectionReason::Ambiguous);
	TestTrue(TEXT("Ambiguity admits no foreign meshes"), Model.GetEligibleMeshIds().IsEmpty());
	TestEqual(TEXT("Changing display world clears incompatible mesh selection"), Model.SelectedObjectId.GetMainId(), uint64(0));
	TestTrue(TEXT("Changing display world clears the old source filter"), Model.SelectedSource.IsEmpty());
	Model.SetWorldMetadata({3, TEXT("OtherClient"), ENavigationRecordedWorldRole::Client});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Corrected role metadata invalidates the decision"), Model.GetWorldSelection().WorldId, uint64(2));
	const uint64 CurrentGeneration = Model.GetSessionGeneration();
	Model.Reset();
	Model.SetWorldMetadata({2, TEXT("NewServer"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.AddMesh({RewindDebugger::FObjectId(101), 2, TEXT("ReusedNumericId")});
	Model.AppendNavigationEvent(MakeRowEvent(101, 2., Accepted));
	TestFalse(TEXT("Old requests cannot commit reused world and mesh IDs"), Model.CommitWorldSelection(CurrentGeneration, Native));
	TestTrue(TEXT("Reset exposes a stale result until a current commit"), Model.GetWorldSelection().Reason == ENavigationWorldSelectionReason::StaleSession);
	TestTrue(TEXT("Reset and stale request expose no eligible meshes"), Model.GetEligibleMeshIds().IsEmpty());
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Reappearing raw mesh ID does not restore selection"), Model.SelectedObjectId.GetMainId(), uint64(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLateWorldEvidenceTest,
	"System.Navigation.Insights.Rewind.ReadModel.LateWorldEvidenceAndHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLateWorldEvidenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const FNavigationNativeWorldObservation Native{1, ENavigationRecordedWorldRole::Client, true};
	FNavigationStateEvent Window;
	Window.NavDataId = 501;
	Window.Kind = ENavigationRecordKind::ViewerWindow;
	Window.bRemoved = true;
	Model.AppendNavigationEvent(Window);
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Evidence waits for recorded world mapping"), Model.GetWorldSelection().Reason == ENavigationWorldSelectionReason::Unknown);
	Model.AddMesh({RewindDebugger::FObjectId(501), 2, TEXT("LateMesh")});
	Model.SetWorldMetadata({2, TEXT("LateServer"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Closed window history becomes eligible when metadata arrives"), Model.IsMeshEligible(501));
	Model.AddMesh({RewindDebugger::FObjectId(502), 3, TEXT("HistogramOnly")});
	Model.SetWorldMetadata({3, TEXT("Client"), ENavigationRecordedWorldRole::Client});
	const double Histogram[] = {0.};
	Model.AppendNavigationEvent(MakeMetricsEvent(502, 2., Histogram));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Histogram-only data creates another distinct candidate"), Model.GetWorldCandidates().Num(), 2);
	TestEqual(TEXT("Server still wins over histogram-only client"), Model.GetWorldSelection().WorldId, uint64(2));
	Model.AddMesh({RewindDebugger::FObjectId(501), 3, TEXT("CorrectedMesh")});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Corrected mapping collapses distinct worlds"), Model.GetWorldCandidates().Num(), 1);
	TestTrue(TEXT("Corrected client mapping no longer qualifies for fallback"), Model.GetWorldSelection().Reason == ENavigationWorldSelectionReason::Unknown);
	Model.AddMesh({RewindDebugger::FObjectId(503), 1, TEXT("NativeHistogram")});
	Model.AppendNavigationEvent(MakeMetricsEvent(503, 3., Histogram));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("Native accepted data wins without role metadata"), Model.GetWorldSelection().Reason == ENavigationWorldSelectionReason::Native);
	TestTrue(TEXT("Only native-world mesh IDs are admitted"), Model.IsMeshEligible(503) && !Model.IsMeshEligible(501));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventIngestionVisitsTest,
	"System.Navigation.Insights.Rewind.ReadModel.PointTimelineVisitsAndLateEntries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventIngestionVisitsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	TGuardValue<double> HistorySetting(GetMutableDefault<UNavigationRewindSettings>()->KeepHistoryMinutes, 10.);
	FNavigationEventReadModel Model;
	const RewindDebugger::FObjectId MeshId(301);
	Model.AddMesh({MeshId, 7, TEXT("Mesh")});
	FNavigationTilesProvider Provider;
	uint64 Cursor = 0;
	uint64 Visits = 0;
	constexpr int32 InitialCount = 128;
	for (int32 EntryIndex = 0; EntryIndex < InitialCount; ++EntryIndex)
	{
		AppendToProvider(Provider, MakeRowEvent(301, 100. + EntryIndex, TEXT("Dirty: source=Initial")));
		Visits += ReadNewEvents(Provider, Cursor, Model);
	}
	TestEqual(TEXT("Each appended entry is visited once"), Visits, uint64(InitialCount));
	TestEqual(TEXT("Consumed visits never duplicate decoded rows"), Model.Events.Num(), InitialCount);
	AppendToProvider(Provider, MakeRowEvent(301, 3.25, TEXT("Dirty: source=Late")));
	AppendToProvider(Provider, MakeRowEvent(301, 4.5, TEXT("Dirty: source=Late")));
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Late rows are ingested exactly once"), Model.Events.Num(), InitialCount + 2);
	TestEqual(TEXT("Unchanged provider causes no visits"), ReadNewEvents(Provider, Cursor, Model), uint64(0));
	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(7, MeshId, NAME_None, TEXT("Late"), Rows);
	if (TestEqual(TEXT("Both late rows remain independently addressable"), Rows.Num(), 2))
	{
		TestEqual(TEXT("Delayed entry retains its original recording time"), Rows[0]->RecordingTime, 3.25);
		TestEqual(TEXT("Each late row retains its own recording time"), Rows[1]->RecordingTime, 4.5);
	}
	const uint64 Generation = Model.GetSessionGeneration();
	Model.Reset();
	Model.AddMesh({MeshId, 7, TEXT("NewSessionMesh")});
	FNavigationTilesProvider NewProvider;
	uint64 NewCursor = 0;
	AppendToProvider(NewProvider, MakeRowEvent(301, 1., TEXT("Dirty: source=Late")));
	TestEqual(TEXT("The new session starts at its first entry"), ReadNewEvents(NewProvider, NewCursor, Model), uint64(1));
	TestTrue(TEXT("Session reset advances the generation"), Model.GetSessionGeneration() > Generation);
	TestEqual(TEXT("Session reset clears the old rows"), Model.Events.Num(), 1);
	TestEqual(TEXT("The new session's unchanged provider causes no visits"), ReadNewEvents(NewProvider, NewCursor, Model), uint64(0));
	TestEqual(TEXT("The new session entry is consumed only once"), Model.Events.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationIndependentWorldHistoryTest,
	"System.Navigation.Insights.Rewind.ReadModel.IndependentWorldHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationIndependentWorldHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	TGuardValue<double> HistorySetting(GetMutableDefault<UNavigationRewindSettings>()->KeepHistoryMinutes, 10.);
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Fast")});
	Model.AddMesh({RewindDebugger::FObjectId(502), 2, TEXT("Slow")});
	Model.AppendNavigationEvent(MakeRowEvent(501, 0., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 701., TEXT("Fast")));
	Model.AppendNavigationEvent(MakeRowEvent(502, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(502, 2., TEXT("Slow")));
	TestEqual(TEXT("The fast world's cut uses its own elapsed clock"), Model.GetEventsFoldedBefore(501), 101.);
	TestEqual(TEXT("The slower world's current history is untrimmed"), Model.GetEventsFoldedBefore(502), -DBL_MAX);
	FNavigationCursorState State;
	Model.StateModel.ReadAt(2., 1., State);
	TestFalse(TEXT("A fast world's folded future state does not leak into the slow cursor"), State.Meshes.Contains(501));
	if (TestTrue(TEXT("A world arriving after another world's cut still retains its current state"), State.Meshes.Contains(502)))
	{
		TestTrue(TEXT("The slow world's tile remains available"), State.Meshes.FindChecked(502).Tiles.Contains({2, 3, 0}));
	}
	Model.StateModel.ReadAt(701., 1., State);
	if (TestTrue(TEXT("A later fast-world seek restores its folded baseline"), State.Meshes.Contains(501)))
	{
		TestTrue(TEXT("The fast-world baseline retains its tile"), State.Meshes.FindChecked(501).Tiles.Contains({0, 0, 0}));
	}
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 77;
	Query.OwnerId = 7;
	Query.WorldId = 3;
	Query.RecordingTime = 1.;
	FNavigationStateEvent QueryEvent;
	QueryEvent.Kind = ENavigationRecordKind::Pathfind;
	QueryEvent.Time = Query.RecordingTime;
	QueryEvent.Pathfinding = MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query);
	Model.AppendNavigationEvent(QueryEvent);
	TestTrue(TEXT("A navdata-free pathfind uses its recorded world clock"), Model.PathfindingQueries.Contains(Query.Id));
	for (int32 Index = 0; Index <= FNavigationEventReadModel::HistorySafetyEventLimit; ++Index)
	{
		Model.AppendNavigationEvent(MakeRowEvent(502, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0")));
	}
	TestTrue(TEXT("Independent clocks still obey the shared hard memory limit"),
		Model.Events.Num() <= FNavigationEventReadModel::HistorySafetyEventLimit);
	TestEqual(TEXT("A slower world can be cut explicitly by memory pressure"), Model.GetHistoryCutReason(), FString(TEXT("memory limit")));
	TestTrue(TEXT("The memory cut is local to the affected clock"), Model.GetEventsFoldedBefore(502) > 1.);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventFoldingTest,
	"System.Navigation.Insights.Rewind.ReadModel.SharedHistoryCut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventFoldingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	TGuardValue<double> HistorySetting(GetMutableDefault<UNavigationRewindSettings>()->KeepHistoryMinutes, 10.);
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Busy")});
	Model.AddMesh({RewindDebugger::FObjectId(502), 1, TEXT("Quiet")});
	Model.AppendNavigationEvent(MakeRowEvent(501, 0., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(502, 1., TEXT("Quiet")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 1., TEXT("Busy")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 601., TEXT("Newest")));
	Model.UpdateHistoryRetention(10.);
	TestEqual(TEXT("The time setting cuts at newest minus ten minutes"), Model.GetEventsFoldedBefore(), 1.);
	TestEqual(TEXT("The state and row stores share one cut"), Model.StateModel.GetTrimmedBefore(), 1.);
	TestEqual(TEXT("Rows at the cut are retained"), Model.Events.Num(), 3);
	TestEqual(TEXT("The cut explains its time-setting cause"), Model.GetHistoryCutReason(), FString(TEXT("time setting")));

	Model.AppendNavigationEvent(MakeDirtyEvent(501, 0.5, TEXT("TooLate")));
	Model.AppendNavigationEvent(MakeDirtyEvent(502, 1., TEXT("AtCut")));
	TestEqual(TEXT("Late rows before the cut are dropped and rows at it survive"), Model.Events.Num(), 4);
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 602., TEXT("MoveCut")));
	FNavigationCursorState State;
	Model.StateModel.ReadAt(602., 1., State);
	TestEqual(TEXT("Both stores advance to the same time"), Model.StateModel.GetTrimmedBefore(), Model.GetEventsFoldedBefore());
	TestEqual(TEXT("The quiet mesh folds at the shared cut"), State.Meshes.FindChecked(502).DirtyRequests.Num(), 0);
	TestEqual(TEXT("The busy mesh retains newer requests"), State.Meshes.FindChecked(501).DirtyRequests.Num(), 2);
	TestEqual(TEXT("Folding retains the tile state at the cut"),
		State.Meshes.FindChecked(501).Tiles.FindChecked({0, 0, 0}).State, ENavigationTileState::Running);
	const TArray<FNavigationDirtySourceSummary> QuietSources = State.Meshes.FindChecked(502).GetDirtySources();
	if (TestEqual(TEXT("The quiet mesh keeps one folded source per name"), QuietSources.Num(), 2))
	{
		int32 FoldedRequests = 0;
		for (const FNavigationDirtySourceSummary& Source : QuietSources)
		{
			FoldedRequests += Source.Totals.Requests;
		}
		TestEqual(TEXT("The quiet mesh's folded totals remain available"), FoldedRequests, 2);
	}
	Model.Reset();
	TestEqual(TEXT("Reset clears the shared cut"), Model.GetEventsFoldedBefore(), -DBL_MAX);
	FNavigationEventReadModel EqualTime;
	for (const uint64 QueryId : {9ull, 2ull, 7ull})
	{
		const TSharedRef<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> Query =
			MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>();
		Query->Id = QueryId;
		Query->OwnerId = 7;
		Query->RecordingTime = 8.;
		FNavigationStateEvent Event;
		Event.Time = 8.;
		Event.Pathfinding = Query;
		EqualTime.AppendNavigationEvent(Event);
	}
	TestEqual(TEXT("Equal-time owner pathfinds sort by query ID"),
		EqualTime.PathfindingQueriesByOwner.FindChecked(7), TArray<uint64>({2, 7, 9}));
	FNavigationEventReadModel Ordered;
	for (const double Time : {70., 5., 60.})
	{
		const TSharedRef<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe> Query =
			MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>();
		Query->Id = static_cast<uint64>(Time);
		Query->OwnerId = 7;
		Query->NavDataId = 909;
		Query->RecordingTime = Time;
		FNavigationStateEvent Event;
		Event.Time = Time;
		Event.Pathfinding = Query;
		Ordered.AppendNavigationEvent(Event);
		const TSharedRef<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> Invalidation =
			MakeShared<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>();
		Invalidation->NavDataId = 909;
		Invalidation->RecordingTime = Time;
		Event.Pathfinding.Reset();
		Event.PathInvalidation = Invalidation;
		Ordered.AppendNavigationEvent(Event);
		const TSharedRef<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe> Async =
			MakeShared<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>();
		Async->AsyncId = 1;
		Async->NavDataId = 909;
		Async->RecordingTime = Time;
		Event.PathInvalidation.Reset();
		Event.PathfindingAsync = Async;
		Ordered.AppendNavigationEvent(Event);
		const double Values[] = {Time};
		Ordered.AppendNavigationEvent(MakeMetricsEvent(0, Time, Values));
	}
	Ordered.UpdateHistoryRetention(1.);
	TestEqual(TEXT("Out-of-order owner pathfinds expire only their sorted prefix"),
		Ordered.PathfindingQueriesByOwner.FindChecked(7), TArray<uint64>({60, 70}));
	TestFalse(TEXT("Expired pathfind payloads leave the map"), Ordered.PathfindingQueries.Contains(5));
	TestEqual(TEXT("Invalidation expiry retains newer arrivals"), Ordered.PathfindingInvalidations.Num(), 2);
	TestEqual(TEXT("Async expiry retains newer arrivals"), Ordered.PathfindingAsyncEvents.FindChecked(1).Num(), 2);
	TestEqual(TEXT("Loss expiry retains newer arrivals and the earlier baseline"), Ordered.Samples.Num(), 3);
	if (Ordered.Samples.IsValidIndex(0))
	{
		TestEqual(TEXT("The retained loss baseline precedes the cut"), Ordered.Samples[0].RecordingTime, 5.);
	}
	const uint64* const OwnerStorage = Ordered.PathfindingQueriesByOwner.FindChecked(7).GetData();
	Ordered.AppendNavigationEvent(MakeRowEvent(0, 10., TEXT("Info: name=AtCut")));
	Ordered.AppendNavigationEvent(MakeRowEvent(0, 71., TEXT("Info: name=Advance")));
	Ordered.UpdateHistoryRetention(1.);
	TestEqual(TEXT("The aggregate cut retains the independent pathfinding domain's boundary"), Ordered.GetEventsFoldedBefore(), 10.);
	TestTrue(TEXT("Advancing retention without expired pathfinds preserves the owner index storage"),
		Ordered.PathfindingQueriesByOwner.FindChecked(7).GetData() == OwnerStorage);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationOversizedGroupFoldTest,
	"System.Navigation.Insights.Rewind.ReadModel.MemoryHistoryCut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationOversizedGroupFoldTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	for (int32 Index = 0; Index <= FNavigationEventReadModel::HistorySafetyEventLimit; ++Index)
	{
		Model.AppendNavigationEvent(MakeDirtyEvent(501, Index * 0.001, TEXT("Wall")));
	}
	TestTrue(TEXT("The safety limit releases the oldest complete timestamps"),
		Model.Events.Num() <= FNavigationEventReadModel::HistorySafetyEventLimit);
	TestTrue(TEXT("The safety limit moves the cut within the kept time span"), Model.GetEventsFoldedBefore() > 0.);
	TestEqual(TEXT("The safety cut is shared with the state model"),
		Model.GetEventsFoldedBefore(), Model.StateModel.GetTrimmedBefore());
	TestEqual(TEXT("The cut names its memory cause"), Model.GetHistoryCutReason(), FString(TEXT("memory limit")));
	FNavigationCursorState State;
	Model.StateModel.ReadAt(50., 1., State);
	TestEqual(TEXT("Dirty requests use the same safety cut"),
		State.Meshes.FindChecked(501).DirtyRequests.Num(), Model.Events.Num());

	const double Cut = Model.GetEventsFoldedBefore();
	const int32 BeforeLate = Model.Events.Num();
	Model.AppendNavigationEvent(MakeDirtyEvent(501, Cut, TEXT("AtCut")));
	TestEqual(TEXT("The shared cut allows late rows at its timestamp"), Model.Events.Num(), BeforeLate + 1);
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 50., TEXT("Newest")));
	TestEqual(TEXT("The newest timestamp remains open for more rows"), Model.Events.Last()->RecordingTime, 50.);

	FNavigationEventReadModel Paused;
	Paused.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	for (int32 Index = 0; Index <= FNavigationEventReadModel::HistorySafetyEventLimit; ++Index)
	{
		FNavigationStateEvent Event;
		Event.Time = 1.;
		Event.NavDataId = 501;
		switch (Index % 4)
		{
			case 0:
			{
				Event = MakeDirtyEvent(501, 1., TEXT("Paused"));
				break;
			}
			case 1:
			{
				UE::Navigation::FPathfindingRecord Query;
				Query.Id = Index;
				Query.OwnerId = Index;
				Query.NavDataId = 501;
				Query.WorldId = 1;
				Query.RecordingTime = 1.;
				Event.Kind = ENavigationRecordKind::Pathfind;
				Event.Pathfinding = MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query);
				break;
			}
			case 2:
			{
				UE::Navigation::FPathfindingInvalidation Invalidation;
				Invalidation.PathId = Index;
				Invalidation.NavDataId = 501;
				Invalidation.RecordingTime = 1.;
				Event.Kind = ENavigationRecordKind::PathInvalidated;
				Event.PathInvalidation =
					MakeShared<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation);
				break;
			}
			default:
			{
				UE::Navigation::FPathfindingAsyncEvent Async;
				Async.AsyncId = Index;
				Async.NavDataId = 501;
				Async.RecordingTime = 1.;
				Event.Kind = ENavigationRecordKind::PathAsync;
				Event.PathfindingAsync = MakeShared<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>(Async);
				break;
			}
		}

		Paused.AppendNavigationEvent(Event);
	}

	TestTrue(TEXT("An oversized paused timestamp folds every row in the group"), Paused.Events.IsEmpty());
	TestTrue(TEXT("The paused cut passes the entire timestamp"), Paused.GetEventsFoldedBefore() > 1.);
	TestEqual(TEXT("The paused divider identifies the safety bound"), Paused.GetHistoryCutReason(), FString(TEXT("memory limit")));
	TestTrue(TEXT("Paused queries and owner indexes are released"),
		Paused.PathfindingQueries.IsEmpty() && Paused.PathfindingQueriesByOwner.IsEmpty());
	TestTrue(TEXT("Paused invalidations and async stages are released"),
		Paused.PathfindingInvalidations.IsEmpty() && Paused.PathfindingAsyncEvents.IsEmpty());
	Paused.StateModel.ReadAt(2., 1., State);
	TestTrue(TEXT("Paused dirty requests fold with their rows"), State.Meshes.FindChecked(501).DirtyRequests.IsEmpty());
	Paused.AppendNavigationEvent(MakeDirtyEvent(501, 1., TEXT("StillPaused")));
	TestTrue(TEXT("Continued recording at the folded timestamp cannot regrow retained history"), Paused.Events.IsEmpty());
	Paused.AppendNavigationEvent(MakeDirtyEvent(501, 2., TEXT("Resumed")));
	TestEqual(TEXT("A resumed clock retains its next complete timestamp"), Paused.Events.Num(), 1);

	FNavigationEventReadModel AtZero;
	FNavigationStateEvent ZeroTime;
	for (int32 Index = 0; Index <= FNavigationEventReadModel::HistorySafetyEventLimit; ++Index)
	{
		AtZero.AppendNavigationEvent(ZeroTime);
	}

	TestTrue(TEXT("The initial zero timestamp also advances the safety cut"), AtZero.GetEventsFoldedBefore() > 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationProviderTimestampRetentionTest,
	"System.Navigation.Insights.Rewind.ReadModel.ProviderTimestampRetention",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationProviderTimestampRetentionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	UNavigationRewindSettings* const Settings = GetMutableDefault<UNavigationRewindSettings>();
	const double PreviousKeepMinutes = Settings->KeepHistoryMinutes;
	ON_SCOPE_EXIT
	{
		Settings->KeepHistoryMinutes = PreviousKeepMinutes;
	};
	Settings->KeepHistoryMinutes = 10.;

	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("ProviderTimestampRetention"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);
	constexpr int32 GroupSize = FNavigationEventReadModel::HistorySafetyEventLimit + 300;
	for (int32 Index = 0; Index < GroupSize; ++Index)
	{
		AppendToProvider(*Provider, MakeDirtyEvent(501, 1., TEXT("Paused")));
	}

	AppendToProvider(*Provider, MakeDirtyEvent(501, 2., TEXT("Resumed")));
	FNavigationEventReadModel Model;
	Model.SetSession(Session);
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	Model.Refresh(Session, Model.GetSessionGeneration());
	FNavigationCursorState State;
	Model.StateModel.ReadAt(3., 1., State);
	const FNavigationCursorMesh* const Mesh = State.Meshes.Find(501);
	if (!TestNotNull(TEXT("Provider ingestion retains the recorded mesh"), Mesh))
	{
		return false;
	}

	int32 PausedRequests = 0;
	for (const FNavigationDirtySourceSummary& Source : Mesh->GetDirtySources())
	{
		if (Source.Source == TEXT("Paused"))
		{
			PausedRequests += Source.Totals.Requests;
		}
	}

	TestEqual(TEXT("A provider checkpoint folds the complete oversized timestamp without losing its tail"),
		PausedRequests, GroupSize);
	TestEqual(TEXT("Only the resumed timestamp retains an event row"), Model.Events.Num(), 1);
	const TSharedRef<TraceServices::IAnalysisSession> DomainSession =
		TraceServices::CreateAnalysisSession(0, TEXT("PathfindingHistoryDomains"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> DomainProvider = MakeShared<FNavigationTilesProvider>();
	DomainSession->AddProvider("NavigationTilesProvider", DomainProvider, DomainProvider);
	UE::Navigation::FPathfindingRecord Query;
	Query.Id = 1;
	Query.NavDataId = 1000;
	Query.WorldId = 200;
	Query.RecordingTime = 1.;
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfinding(Query);
	}
	UE::Navigation::FPathfindingAsyncEvent Async;
	Async.AsyncId = 1;
	Async.NavDataId = 1001;
	Async.RecordingTime = 0.;
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingAsync(Async);
	}
	Async.AsyncId = 2;
	Async.NavDataId = 1002;
	Async.RecordingTime = 601.;
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingAsync(Async);
	}
	FNavigationEventReadModel DomainModel;
	DomainModel.SetSession(DomainSession);
	DomainModel.AddMesh({RewindDebugger::FObjectId(500), 100, TEXT("OtherClock")});
	DomainModel.Refresh(DomainSession, DomainModel.GetSessionGeneration());
	TestTrue(TEXT("Unresolved async navigation identities retain independent clocks"),
		DomainModel.PathfindingAsyncEvents.Contains(1) && DomainModel.PathfindingAsyncEvents.Contains(2));
	UE::Navigation::FPathfindingIdentity Identity;
	Identity.Id = 1000;
	Identity.ObjectId = 500;
	Identity.WorldId = 100;
	Identity.Kind = UE::Navigation::EPathfindingOwnerKind::NavigationData;
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingIdentity(Identity);
	}
	AppendToProvider(*DomainProvider, MakeDirtyEvent(500, 601., TEXT("OtherClock")));
	DomainModel.Refresh(DomainSession, DomainModel.GetSessionGeneration());
	TestTrue(TEXT("Late navigation identity metadata preserves the query's explicit world retention"),
		DomainModel.PathfindingQueries.Contains(1));
	Async.AsyncId = 3;
	Async.NavDataId = 2000;
	Async.RecordingTime = 0.;
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingAsync(Async);
		Async.RecordingTime = 601.;
		DomainProvider->AppendPathfindingAsync(Async);
	}
	DomainModel.Refresh(DomainSession, DomainModel.GetSessionGeneration());
	if (!TestTrue(TEXT("The unresolved raw history domain retains its current async payload"),
		DomainModel.PathfindingAsyncEvents.Contains(3)))
	{
		return false;
	}
	TestEqual(TEXT("The unresolved raw history domain expires its old async payload"),
		DomainModel.PathfindingAsyncEvents.FindChecked(3).Num(), 1);
	Identity.Id = 2000;
	Identity.ObjectId = 600;
	Identity.WorldId = 300;
	DomainModel.AddMesh({RewindDebugger::FObjectId(600), 300, TEXT("ResolvedRawClock")});
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingIdentity(Identity);
	}
	DomainModel.Refresh(DomainSession, DomainModel.GetSessionGeneration());
	TestEqual(TEXT("Late mesh identity metadata carries the raw history cut to the mesh divider"),
		DomainModel.GetEventsFoldedBefore(600), 1.);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventWindowTest,
	"System.Navigation.Insights.Rewind.ReadModel.WindowAndDisplayCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEventWindowTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	for (int32 Index = 1200; Index >= 0; --Index)
	{
		Model.AppendNavigationEvent(MakeRowEvent(501, Index * 0.01, TEXT("Dirty: source=Wall")));
	}
	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(1, RewindDebugger::FObjectId(), NAME_None, FString(), Rows, 4., 6.);
	if (TestEqual(TEXT("Binary-search window includes both endpoints"), Rows.Num(), 201))
	{
		TestEqual(TEXT("Out-of-order arrivals remain time sorted"), Rows[0]->RecordingTime, 4.);
		TestEqual(TEXT("The window excludes future rows"), Rows.Last()->RecordingTime, 6.);
	}
	TestEqual(TEXT("A read window never drops stored history"), Model.Events.Num(), 1201);
	Model.FilterEvents(1, RewindDebugger::FObjectId(), NAME_None, FString(), Rows, 0., 12.);
	SNavigationDetails::AddDividers(Rows, 0., Model.GetSessionGeneration(), TEXT("time setting"));
	SNavigationDetails::LimitEventRows(Rows, 0.);
	if (TestEqual(TEXT("The display cap includes the cut divider"), Rows.Num(), 1000))
	{
		TestEqual(TEXT("The newest event remains first"), Rows[0]->RecordingTime, 12.);
		TestTrue(TEXT("The cut divider survives truncation"), Rows.Last()->Kind == ENavigationRecordKind::Baseline);
		TestTrue(TEXT("The divider includes the shared reason"), Rows.Last()->Message.Contains(TEXT("time setting")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPreferredMeshTest,
	"System.Navigation.Insights.Rewind.ReadModel.PreferredMeshComesBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPreferredMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	const FNavigationNativeWorldObservation Native{1, ENavigationRecordedWorldRole::Client, true};
	const TCHAR* const Accepted = TEXT("Info: name=ServerMesh");
	Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.AddMesh({RewindDebugger::FObjectId(601), 2, TEXT("ServerMesh")});
	Model.AppendNavigationEvent(MakeRowEvent(601, 1., Accepted));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestTrue(TEXT("The recorded mesh is eligible"), Model.IsMeshEligible(601));
	Model.SelectMesh(RewindDebugger::FObjectId(601));

	Model.SetWorldMetadata({3, TEXT("OtherServer"), ENavigationRecordedWorldRole::ListenServer});
	Model.AddMesh({RewindDebugger::FObjectId(603), 3, TEXT("OtherMesh")});
	FNavigationStateEvent Removed;
	Removed.NavDataId = 603;
	Removed.Kind = ENavigationRecordKind::Lifecycle;
	Removed.bRemoved = true;
	Model.AppendNavigationEvent(Removed);
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("An ambiguous world clears the selection"), Model.SelectedObjectId.GetMainId(), uint64(0));
	Model.SetWorldMetadata({3, TEXT("OtherClient"), ENavigationRecordedWorldRole::Client});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("The chosen mesh comes back once it is eligible again"), Model.SelectedObjectId.GetMainId(), uint64(601));

	Model.SelectMesh(RewindDebugger::FObjectId());
	Model.SetWorldMetadata({3, TEXT("OtherServer"), ENavigationRecordedWorldRole::ListenServer});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	Model.SetWorldMetadata({3, TEXT("OtherClient"), ENavigationRecordedWorldRole::Client});
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("Choosing all navmeshes is kept as well"), Model.SelectedObjectId.GetMainId(), uint64(0));

	Model.SelectMesh(RewindDebugger::FObjectId(601));
	Model.Reset();
	Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
	Model.AddMesh({RewindDebugger::FObjectId(601), 2, TEXT("ReusedNumericId")});
	Model.AppendNavigationEvent(MakeRowEvent(601, 1., Accepted));
	Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	TestEqual(TEXT("A new session does not restore a reused raw mesh ID"), Model.SelectedObjectId.GetMainId(), uint64(0));

	// Stop resets the model twice but keeps the analysis session; a new recording starts a new one.
	const auto StartRecording = []()
	{
		const TSharedPtr<const TraceServices::IAnalysisSession> Session =
			FModuleManager::LoadModuleChecked<ITraceServicesModule>("TraceServices").GetAnalysisService()->StartAnalysis(
				~0u, TEXT("NavigationPreferredMeshTest"), MakeUnique<FEmptyTraceStream>());
		// A session does not stop its analysis thread when released, so it must finish before the test drops it.
		if (Session)
		{
			Session->Wait();
		}
		return Session;
	};
	const auto ReadRecording = [&Model, &Native, Accepted]()
	{
		Model.SetWorldMetadata({2, TEXT("Server"), ENavigationRecordedWorldRole::DedicatedServer});
		Model.AddMesh({RewindDebugger::FObjectId(601), 2, TEXT("ServerMesh")});
		Model.AppendNavigationEvent(MakeRowEvent(601, 1., Accepted));
		Model.CommitWorldSelection(Model.GetSessionGeneration(), Native);
	};
	const TSharedPtr<const TraceServices::IAnalysisSession> Recording = StartRecording();
	if (!TestTrue(TEXT("A recording session starts"), Recording.IsValid()))
	{
		return false;
	}
	Model.SetSession(Recording);
	ReadRecording();
	Model.SelectMesh(RewindDebugger::FObjectId(601));
	Model.Reset();
	Model.SetSession(Recording);
	ReadRecording();
	TestEqual(TEXT("The chosen mesh survives Stop of the same recording"), Model.SelectedObjectId.GetMainId(), uint64(601));
	const TSharedPtr<const TraceServices::IAnalysisSession> NextRecording = StartRecording();
	Model.SetSession(NextRecording);
	ReadRecording();
	TestEqual(TEXT("A new recording clears the chosen mesh"), Model.SelectedObjectId.GetMainId(), uint64(0));
	return true;
}

#endif
