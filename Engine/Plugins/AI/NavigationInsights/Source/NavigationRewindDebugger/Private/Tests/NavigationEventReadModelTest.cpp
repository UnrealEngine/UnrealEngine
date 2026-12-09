// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationEventReadModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Common/ProviderLock.h"
#include "Containers/ArrayView.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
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
		Event.SetMetrics(Values);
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
		Provider.ReadEvents(Cursor, [&Model, &Visits](const FNavigationStateEventRef& Event)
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
	TestTrue(TEXT("Histogram-only entries need no text row"), Model.GetEvents().IsEmpty());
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
	const TWeakPtr<FNavigationEventRow> WeakRow = Model.GetEvents()[0];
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
	TestEqual(TEXT("Initial provider entry consumed"), Model.GetEvents().Num(), 1);
	AppendToProvider(Provider, MakeRowEvent(301, 10., Row));
	AppendToProvider(Provider, MakeRowEvent(301, 20., Row));
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Late and equal timestamps are each consumed"), Model.GetEvents().Num(), 3);
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Unchanged provider is not decoded twice"), Model.GetEvents().Num(), 3);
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
	TestEqual(TEXT("A stopped mesh keeps its cumulative counter long after its last sample"),
		Model.GetDroppedRecordsAt(1, MeshA, 1000.), 5.);
	TestEqual(TEXT("Every mesh keeps its latest counter"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 1000.), 105.);
	AppendDropped(402, 1010., 150.);
	TestEqual(TEXT("A later sample supersedes the earlier one"),
		Model.GetDroppedRecordsAt(1, RewindDebugger::FObjectId(), 1010.), 155.);
	TestEqual(TEXT("Scrubbing back to the start still reads the first counters"),
		Model.GetDroppedRecordsAt(1, MeshA, 10.), 2.);
	TestEqual(TEXT("The model keeps every sample of the session"), Model.Samples.Num(), 5);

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
	Settings.GetOrAddRarePayload().Setting = FName("ai.debug.nav.Tiles.WindowTiles");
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
	TestEqual(TEXT("Consumed visits never duplicate decoded rows"), Model.GetEvents().Num(), InitialCount);
	AppendToProvider(Provider, MakeRowEvent(301, 3.25, TEXT("Dirty: source=Late")));
	AppendToProvider(Provider, MakeRowEvent(301, 4.5, TEXT("Dirty: source=Late")));
	ReadNewEvents(Provider, Cursor, Model);
	TestEqual(TEXT("Late rows are ingested exactly once"), Model.GetEvents().Num(), InitialCount + 2);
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
	TestEqual(TEXT("Session reset clears the old rows"), Model.GetEvents().Num(), 1);
	TestEqual(TEXT("The new session's unchanged provider causes no visits"), ReadNewEvents(NewProvider, NewCursor, Model), uint64(0));
	TestEqual(TEXT("The new session entry is consumed only once"), Model.GetEvents().Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWholeSessionHistoryTest,
	"System.Navigation.Insights.Rewind.ReadModel.WholeSessionHistory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWholeSessionHistoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// The removed time setting kept 10 minutes by default and 60 at most; these events span more than both.
	constexpr double LongAfter = 3700.;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Fast")});
	Model.AddMesh({RewindDebugger::FObjectId(502), 2, TEXT("Slow")});
	Model.AppendNavigationEvent(MakeRowEvent(501, 0., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 0.5, TEXT("Early")));
	Model.AppendNavigationEvent(MakeRowEvent(501, LongAfter, TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, LongAfter + 1., TEXT("Fast")));
	Model.AppendNavigationEvent(MakeRowEvent(502, 1., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(502, 2., TEXT("Slow")));
	TestEqual(TEXT("Every row stays listed"), Model.GetEvents().Num(), 6);
	const TOptional<double> Earliest = Model.GetEarliestEventTime();
	TestTrue(TEXT("The earliest event stays reachable"), Earliest.IsSet() && Earliest.GetValue() == 0.);

	FNavigationCursorState State;
	Model.StateModel.ReadAt(1., 1., State);
	if (TestTrue(TEXT("The fast world exists at the start of the recording"), State.Meshes.Contains(501)))
	{
		const FNavigationCursorTile* const Tile = State.Meshes.FindChecked(501).Tiles.Find({0, 0, 0});
		TestTrue(TEXT("Scrubbing back an hour restores the early tile state"), Tile && Tile->State == ENavigationTileState::Running);
		TestEqual(TEXT("Scrubbing back an hour restores the early dirty request"), State.Meshes.FindChecked(501).DirtyRequests.Num(), 1);
	}
	Model.StateModel.ReadAt(2., 1., State);
	if (TestTrue(TEXT("The slow world keeps its early state"), State.Meshes.Contains(502)))
	{
		TestTrue(TEXT("The slow world's tile remains available"), State.Meshes.FindChecked(502).Tiles.Contains({2, 3, 0}));
	}
	Model.StateModel.ReadAt(LongAfter + 1., 1., State);
	if (TestTrue(TEXT("The fast world exists at the end"), State.Meshes.Contains(501)))
	{
		const FNavigationCursorTile* const Tile = State.Meshes.FindChecked(501).Tiles.Find({0, 0, 0});
		TestTrue(TEXT("The late tile state replaces the early one"), Tile && Tile->State == ENavigationTileState::Rebuilt);
	}
	Model.StateModel.ReadAt(1., 1., State);
	const FNavigationCursorTile* const Rewound = State.Meshes.Contains(501) ? State.Meshes.FindChecked(501).Tiles.Find({0, 0, 0}) : nullptr;
	TestTrue(TEXT("Scrubbing back again after the late read restores the early state"),
		Rewound && Rewound->State == ENavigationTileState::Running);

	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(1, RewindDebugger::FObjectId(501), NAME_None, TEXT("source=Early"), Rows);
	TestEqual(TEXT("The raw text search finds a row an hour older than the newest"), Rows.Num(), 1);

	// The removed safety limit folded history past this many rows.
	constexpr int32 RemovedEventLimit = 50000;
	for (int32 Index = 0; Index <= RemovedEventLimit; ++Index)
	{
		Model.AppendNavigationEvent(MakeRowEvent(502, 3., TEXT("Tiles: x=2 y=3 layer=0 state=Running z_known=0")));
	}
	TestEqual(TEXT("More rows than the removed limit all stay listed"), Model.GetEvents().Num(), RemovedEventLimit + 7);
	Model.FilterEvents(1, RewindDebugger::FObjectId(501), NAME_None, TEXT("source=Early"), Rows);
	TestEqual(TEXT("The oldest row is still found after the extra rows"), Rows.Num(), 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLateRowsTest,
	"System.Navigation.Insights.Rewind.ReadModel.LateRowsAndOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLateRowsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Busy")});
	Model.AddMesh({RewindDebugger::FObjectId(502), 1, TEXT("Quiet")});
	Model.AppendNavigationEvent(MakeRowEvent(501, 0., TEXT("Tiles: x=0 y=0 layer=0 state=Running z_known=0")));
	Model.AppendNavigationEvent(MakeDirtyEvent(502, 1., TEXT("Quiet")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 1., TEXT("Busy")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 601., TEXT("Newest")));
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 0.5, TEXT("Late")));
	TestEqual(TEXT("A late row ten minutes older than the newest is kept"), Model.GetEvents().Num(), 5);
	const TOptional<double> Earliest = Model.GetEarliestEventTime();
	TestTrue(TEXT("The earliest time counts the first row, not the latest arrival"), Earliest.IsSet() && Earliest.GetValue() == 0.);
	FNavigationCursorState State;
	Model.StateModel.ReadAt(601., 1., State);
	const TArray<FNavigationDirtySourceSummary> QuietSources = State.Meshes.FindChecked(502).GetDirtySources();
	if (TestEqual(TEXT("The quiet mesh keeps its early source"), QuietSources.Num(), 1))
	{
		TestEqual(TEXT("The quiet mesh's early request still counts"), QuietSources[0].Totals.Requests, 1);
	}
	Model.Reset();
	TestFalse(TEXT("Reset clears the earliest time"), Model.GetEarliestEventTime().IsSet());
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
		Event.SetPathfinding(Query);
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
		Event.SetPathfinding(Query);
		Ordered.AppendNavigationEvent(Event);
		const TSharedRef<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe> Invalidation =
			MakeShared<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>();
		Invalidation->NavDataId = 909;
		Invalidation->RecordingTime = Time;
		Event.SetPathInvalidation(Invalidation);
		Ordered.AppendNavigationEvent(Event);
		const TSharedRef<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe> Async =
			MakeShared<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>();
		Async->AsyncId = 1;
		Async->NavDataId = 909;
		Async->RecordingTime = Time;
		Event.SetPathfindingAsync(Async);
		Ordered.AppendNavigationEvent(Event);
		const double Values[] = {Time};
		Ordered.AppendNavigationEvent(MakeMetricsEvent(0, Time, Values));
	}
	TestEqual(TEXT("Out-of-order owner pathfinds are sorted and all kept"),
		Ordered.PathfindingQueriesByOwner.FindChecked(7), TArray<uint64>({5, 60, 70}));
	TestTrue(TEXT("The oldest pathfind payload stays in the map"), Ordered.PathfindingQueries.Contains(5));
	TestEqual(TEXT("Every invalidation is kept"), Ordered.PathfindingInvalidations.Num(), 3);
	TestEqual(TEXT("Every async stage is kept"), Ordered.PathfindingAsyncEvents.FindChecked(1).Num(), 3);
	TestEqual(TEXT("Every loss sample is kept"), Ordered.Samples.Num(), 3);
	if (Ordered.Samples.IsValidIndex(0))
	{
		TestEqual(TEXT("Loss samples are time sorted"), Ordered.Samples[0].RecordingTime, 5.);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationNoEventCapTest,
	"System.Navigation.Insights.Rewind.ReadModel.NoEventCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationNoEventCapTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// The removed safety limit folded history past this many rows.
	constexpr int32 RemovedEventLimit = 50000;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	for (int32 Index = 0; Index <= RemovedEventLimit; ++Index)
	{
		Model.AppendNavigationEvent(MakeDirtyEvent(501, Index * 0.001, TEXT("Wall")));
	}
	TestEqual(TEXT("Every row past the removed limit stays listed"), Model.GetEvents().Num(), RemovedEventLimit + 1);
	FNavigationCursorState State;
	Model.StateModel.ReadAt(50., 1., State);
	TestEqual(TEXT("Every dirty request stays in the state"),
		State.Meshes.FindChecked(501).DirtyRequests.Num(), Model.GetEvents().Num());
	Model.AppendNavigationEvent(MakeDirtyEvent(501, 0., TEXT("Late")));
	TestEqual(TEXT("A late row at the first timestamp is kept"), Model.GetEvents().Num(), RemovedEventLimit + 2);

	FNavigationEventReadModel Paused;
	Paused.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	for (int32 Index = 0; Index <= RemovedEventLimit; ++Index)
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
				Event.SetPathfinding(MakeShared<UE::Navigation::FPathfindingRecord, ESPMode::ThreadSafe>(Query));
				break;
			}
			case 2:
			{
				UE::Navigation::FPathfindingInvalidation Invalidation;
				Invalidation.PathId = Index;
				Invalidation.NavDataId = 501;
				Invalidation.RecordingTime = 1.;
				Event.Kind = ENavigationRecordKind::PathInvalidated;
				Event.SetPathInvalidation(
					MakeShared<UE::Navigation::FPathfindingInvalidation, ESPMode::ThreadSafe>(Invalidation));
				break;
			}
			default:
			{
				UE::Navigation::FPathfindingAsyncEvent Async;
				Async.AsyncId = Index;
				Async.NavDataId = 501;
				Async.RecordingTime = 1.;
				Event.Kind = ENavigationRecordKind::PathAsync;
				Event.SetPathfindingAsync(MakeShared<UE::Navigation::FPathfindingAsyncEvent, ESPMode::ThreadSafe>(Async));
				break;
			}
		}

		Paused.AppendNavigationEvent(Event);
	}

	// Index % 4 picks the kind: 0 dirty, 1 pathfind, 2 invalidation, 3 async.
	const int32 Total = RemovedEventLimit + 1;
	const int32 PausedDirty = (Total + 3) / 4;
	const int32 PausedPathfinds = (Total + 2) / 4;
	const int32 PausedInvalidated = (Total + 1) / 4;
	const int32 PausedAsync = Total / 4;
	TestEqual(TEXT("A paused timestamp past the removed limit keeps every pathfind"), Paused.PathfindingQueries.Num(), PausedPathfinds);
	TestEqual(TEXT("It keeps every owner index entry"), Paused.PathfindingQueriesByOwner.Num(), PausedPathfinds);
	TestEqual(TEXT("It keeps every invalidation"), Paused.PathfindingInvalidations.Num(), PausedInvalidated);
	TestEqual(TEXT("It keeps every async stage"), Paused.PathfindingAsyncEvents.Num(), PausedAsync);
	Paused.StateModel.ReadAt(2., 1., State);
	TestEqual(TEXT("It keeps every dirty request"), State.Meshes.FindChecked(501).DirtyRequests.Num(), PausedDirty);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSharedEventMemoryTest,
	"System.Navigation.Insights.Rewind.ReadModel.SharedEventMemory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSharedEventMemoryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("SharedEventMemory"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);
	FNavigationEventReadModel Model;
	Model.SetSession(Session);
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	AppendToProvider(*Provider, MakeDirtyEvent(501, 0., TEXT("Warmup")));
	Model.Refresh(Session, Model.GetSessionGeneration());
	const int64 ReadModelBefore = Model.GetAllocatedSize();
	const int64 ProviderBefore = Model.GetProviderAllocatedSize();

	constexpr int32 RowCount = 2000;
	constexpr int32 PathCount = 200;
	constexpr int32 PointCount = 256;
	const FString LongSource = FString::ChrN(200, TEXT('S'));
	int64 PathRecordBytes = 0;
	for (int32 Index = 0; Index < RowCount; ++Index)
	{
		AppendToProvider(*Provider, MakeDirtyEvent(501, 1. + Index * 0.01, *LongSource));
	}
	for (int32 Index = 0; Index < PathCount; ++Index)
	{
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = Index + 1;
		Query.OwnerId = 9;
		Query.NavDataId = 501;
		Query.WorldId = 1;
		Query.RecordingTime = 1. + Index * 0.01;
		Query.Points.SetNum(PointCount);
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfinding(MoveTemp(Query));
		if (const UE::Navigation::FPathfindingRecord* const Stored = Provider->FindPathfindingQuery(Index + 1))
		{
			PathRecordBytes += FNavigationStateMemoryStats::GetPathfindingRecordBytes(*Stored);
		}
	}
	Model.Refresh(Session, Model.GetSessionGeneration());
	TestEqual(TEXT("Every pathfind is indexed"), Model.PathfindingQueries.Num(), PathCount);

	const int64 ReadModelLazyGrowth = Model.GetAllocatedSize() - ReadModelBefore;
	TestTrue(TEXT("Lazy event rows stay unmaterialized during headless refresh"), Model.HasPendingEventRows());
	TestEqual(TEXT("Materializing event rows yields every appended row and pathfind"), Model.GetEvents().Num(), RowCount + PathCount + 1);
	const int64 ReadModelGrowth = Model.GetAllocatedSize() - ReadModelBefore;
	const int64 ProviderGrowth = Model.GetProviderAllocatedSize() - ProviderBefore;
	// Decoded Dirty rows intern repeated Source strings, so per-event storage is struct + DirtyPayload without per-event Source copies.
	const int64 ExpectedProviderBytes = RowCount * (sizeof(FNavigationStateEvent) + sizeof(FNavigationStateEventDirtyPayload)) + PathRecordBytes;
	AddInfo(FString::Printf(TEXT("Read model grew %lld bytes (lazy) -> %lld bytes (materialized) and the provider %lld bytes; expected provider floor %lld bytes."),
		ReadModelLazyGrowth, ReadModelGrowth, ProviderGrowth, ExpectedProviderBytes));
	TestTrue(TEXT("The provider counts the events and pathfind records it stores"), ProviderGrowth >= ExpectedProviderBytes);
	TestTrue(TEXT("The read model does not count the shared events or records"), ReadModelGrowth < ExpectedProviderBytes / 4);
	TestTrue(TEXT("Lazy headless recording avoids allocating EventRow structs before Details opens"),
		ReadModelLazyGrowth < static_cast<int64>(RowCount) * static_cast<int64>(sizeof(FNavigationEventRow)));
	TestTrue(TEXT("The read model still counts its own rows once materialized"),
		ReadModelGrowth >= static_cast<int64>(RowCount) * static_cast<int64>(sizeof(FNavigationEventRow)));

	uint64 ProviderEvents = 0;
	TOptional<double> Earliest;
	Model.ReadProviderEventStats(ProviderEvents, Earliest);
	TestEqual(TEXT("The provider reports every stored event"), ProviderEvents, static_cast<uint64>(RowCount + PathCount + 1));
	TestTrue(TEXT("The provider reports the earliest event time"), Earliest.IsSet() && Earliest.GetValue() == 0.);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationProviderTimestampRetentionTest,
	"System.Navigation.Insights.Rewind.ReadModel.ProviderTimestampRetention",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationProviderTimestampRetentionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("ProviderTimestampRetention"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);
	// More rows at one timestamp than the removed safety limit allowed.
	constexpr int32 GroupSize = 50300;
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

	TestEqual(TEXT("Every request at the oversized timestamp is counted"), PausedRequests, GroupSize);
	TestEqual(TEXT("Every row at the oversized timestamp stays in the read model"), Model.GetEvents().Num(), GroupSize + 1);
	uint64 ProviderEvents = 0;
	TOptional<double> Earliest;
	Model.ReadProviderEventStats(ProviderEvents, Earliest);
	TestEqual(TEXT("The provider reports every row"), ProviderEvents, static_cast<uint64>(GroupSize + 1));
	TestTrue(TEXT("The earliest reachable event is the first paused row"), Earliest.IsSet() && Earliest.GetValue() == 1.);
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
	TestTrue(TEXT("Late navigation identity metadata keeps the query"), DomainModel.PathfindingQueries.Contains(1));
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
	if (!TestTrue(TEXT("The unresolved async identity keeps its payloads"),
		DomainModel.PathfindingAsyncEvents.Contains(3)))
	{
		return false;
	}
	TestEqual(TEXT("Old async payloads stay reachable"), DomainModel.PathfindingAsyncEvents.FindChecked(3).Num(), 2);
	Identity.Id = 2000;
	Identity.ObjectId = 600;
	Identity.WorldId = 300;
	DomainModel.AddMesh({RewindDebugger::FObjectId(600), 300, TEXT("ResolvedRawClock")});
	{
		TraceServices::FProviderEditScopeLock EditScope(*DomainProvider);
		DomainProvider->AppendPathfindingIdentity(Identity);
	}
	DomainModel.Refresh(DomainSession, DomainModel.GetSessionGeneration());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEventWindowTest,
	"System.Navigation.Insights.Rewind.ReadModel.WindowAndAllRows",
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
	TestEqual(TEXT("A read window never drops stored history"), Model.GetEvents().Num(), 1201);
	Model.FilterEvents(1, RewindDebugger::FObjectId(), NAME_None, FString(), Rows, 0., 12.);
	SNavigationDetails::AddDividers(Rows);
	TArray<TSharedPtr<FNavigationEventRow>> EventRows;
	TArray<TSharedPtr<FNavigationEventRow>> EngineRows;
	SNavigationDetails::SplitEventRows(Rows, EventRows, EngineRows);
	if (TestEqual(TEXT("Every row in the window is listed"), EventRows.Num(), 1201))
	{
		TestEqual(TEXT("The newest event is first"), EventRows[0]->RecordingTime, 12.);
		TestEqual(TEXT("The oldest event is last"), EventRows.Last()->RecordingTime, 0.);
		TestFalse(TEXT("No cut divider is added"), EventRows.Last()->Kind == ENavigationRecordKind::Baseline);
	}
	TestEqual(TEXT("Dirty rows are not engine rows"), EngineRows.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationIndexedRowDetailsTest,
	"System.Navigation.Insights.Rewind.ReadModel.IndexedRowDetails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationIndexedRowDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	const FNavigationStateEvent Recorded = MakeDirtyEvent(501, 1.5, TEXT("Door"));
	Model.AppendNavigationEvent(Recorded);
	if (!TestEqual(TEXT("The recorded row is listed"), Model.GetEvents().Num(), 1))
	{
		return false;
	}

	const FNavigationEventRow& Indexed = *Model.GetEvents()[0];
	if (TestNotNull(TEXT("The row points at the shared decoded event"), Indexed.GetDecodedRow()))
	{
		TestTrue(TEXT("The row stores no copy of the text"), Indexed.Message.IsEmpty());
		TestTrue(TEXT("The decoded dirty event drops its raw text"), Indexed.GetDecodedRow()->Message.IsEmpty());
		TestTrue(TEXT("The formatted row text keeps the source for search"), Indexed.GetMessage().Contains(TEXT("source=Door")));
		TestEqual(TEXT("The row source comes from the shared event"), Indexed.GetSource(), FString(TEXT("Door")));
	}

	FNavigationEventRow Copied;
	Copied.ObjectId = Indexed.ObjectId;
	Copied.WorldId = Indexed.WorldId;
	Copied.RecordingTime = Indexed.RecordingTime;
	Copied.Kind = Indexed.Kind;
	Copied.Message = Recorded.Message;
	FLinearColor IndexedColor = FLinearColor::Black;
	FLinearColor CopiedColor = FLinearColor::Black;
	TestEqual(TEXT("The details text matches a row that copies the text"),
		SNavigationDetails::GetEventDisplayText(Indexed, &IndexedColor), SNavigationDetails::GetEventDisplayText(Copied, &CopiedColor));
	TestTrue(TEXT("The details color matches too"), IndexedColor.Equals(CopiedColor));

	TArray<TSharedPtr<FNavigationEventRow>> Rows;
	Model.FilterEvents(1, RewindDebugger::FObjectId(501), NAME_None, TEXT("source=Door"), Rows);
	TestEqual(TEXT("The text search reads the shared text"), Rows.Num(), 1);
	Model.FilterEvents(1, RewindDebugger::FObjectId(501), NAME_None, TEXT("source=Window"), Rows);
	TestEqual(TEXT("The text search rejects other text"), Rows.Num(), 0);

	// Polygon rows keep the blue polygon indicator color even when Row.Event is attached (BugHawk 969985/970125).
	FNavigationStateEvent PolyEvent;
	PolyEvent.NavDataId = 501;
	PolyEvent.Time = 2.;
	PolyEvent.Kind = ENavigationRecordKind::Polygons;
	PolyEvent.SetPolygons(MakeShared<FNavigationTilePolygons>());
	FNavigationEventRow PolyRow;
	PolyRow.ObjectId = RewindDebugger::FObjectId(501);
	PolyRow.RecordingTime = 2.;
	PolyRow.Kind = ENavigationRecordKind::Polygons;
	PolyRow.Event = MakeShared<FNavigationStateEvent, ESPMode::ThreadSafe>(PolyEvent);
	FLinearColor PolyColor = FLinearColor::Black;
	SNavigationDetails::GetEventDisplayText(PolyRow, &PolyColor);
	TestTrue(TEXT("Polygon row with attached Event keeps non-default blue category color"), PolyColor.B > PolyColor.R);

	// Case-sensitive interning keeps distinct spellings (BugHawk 970067).
	const TSharedPtr<const FString, ESPMode::ThreadSafe> InternLower = FNavigationStateModel::InternString(TEXT("Door"));
	const TSharedPtr<const FString, ESPMode::ThreadSafe> InternUpper = FNavigationStateModel::InternString(TEXT("DOOR"));
	if (TestNotNull(TEXT("Lowercase interned"), InternLower.Get()) && TestNotNull(TEXT("Uppercase interned"), InternUpper.Get()))
	{
		TestTrue(TEXT("Case-distinct interned strings keep their exact spelling"),
			InternLower->Equals(TEXT("Door"), ESearchCase::CaseSensitive)
			&& InternUpper->Equals(TEXT("DOOR"), ESearchCase::CaseSensitive));
	}

	// Read-model allocated size includes per-mesh polygon snapshot index (BugHawk 970985/970991).
	const int64 SizeBeforePoly = Model.GetAllocatedSize();
	FNavigationStateEvent IndexedPolyEvent;
	IndexedPolyEvent.NavDataId = 501;
	IndexedPolyEvent.Time = 3.;
	IndexedPolyEvent.Kind = ENavigationRecordKind::Polygons;
	IndexedPolyEvent.SetPolygons(MakeShared<FNavigationTilePolygons>());
	Model.AppendNavigationEvent(IndexedPolyEvent);
	TestTrue(TEXT("GetAllocatedSize accounts for PolygonSnapshotsByMesh entries"),
		Model.GetAllocatedSize() > SizeBeforePoly);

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCompactEventStorageTest,
	"System.Navigation.Insights.Rewind.ReadModel.CompactEventStorage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCompactEventStorageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	FNavigationEventReadModel Model;
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});

	struct FRowCase
	{
		const TCHAR* Name;
		const TCHAR* RawText;
		bool bExpectMessageDropped;
		const TCHAR* SearchToken;
	};
	const FRowCase Cases[] = {
		{TEXT("TilesQueued"),
			TEXT("Tiles: x=2 y=3 layer=1 state=Queued baseline=0 z_known=0 min_x=0.000 min_y=0.000 min_z=0.000 max_x=0.000 max_y=0.000 max_z=0.000 build_ms=-1.000 wait_ms=-1.000 invoker=1 cancelled=0"),
			true, TEXT("state=Queued")},
		{TEXT("TilesRunning"),
			TEXT("Tiles: x=4 y=5 layer=0 state=Running baseline=0 z_known=0 min_x=0.000 min_y=0.000 min_z=0.000 max_x=0.000 max_y=0.000 max_z=0.000 build_ms=-1.000 wait_ms=-1.000 invoker=0 cancelled=0"),
			true, TEXT("x=4 y=5")},
		{TEXT("TilesRebuilt"),
			TEXT("Tiles: x=6 y=7 layer=2 state=Rebuilt baseline=0 z_known=1 min_x=10.000 min_y=20.000 min_z=30.000 max_x=110.000 max_y=120.000 max_z=130.000 build_ms=4.250 wait_ms=1.000 invoker=0 cancelled=0 requeued=1"),
			true, TEXT("wait_ms=1.000")},
		{TEXT("TilesBaselineZeroBuild"),
			TEXT("Tiles: x=7 y=8 layer=0 state=Rebuilt baseline=1 z_known=1 min_x=10.000 min_y=20.000 min_z=30.000 max_x=110.000 max_y=120.000 max_z=130.000 build_ms=0.000 wait_ms=12.000 invoker=0 cancelled=0"),
			true, TEXT("baseline=1")},
		{TEXT("TilesRemoved"),
			TEXT("Tiles: x=8 y=9 layer=-1 state=Removed baseline=0 z_known=0 min_x=0.000 min_y=0.000 min_z=0.000 max_x=0.000 max_y=0.000 max_z=0.000 build_ms=-1.000 wait_ms=-1.000"),
			true, TEXT("state=Removed")},
		{TEXT("Dirty"),
			TEXT("Dirty: sequence=42 source=\"MovingDoor\" source_path=\"/Game/World.Door\" flags=3 tile_marks=2 spawned=1 marked_tiles=\"1:2,3:4\" min_x=10.000 min_y=20.000 min_z=30.000 max_x=40.000 max_y=50.000 max_z=60.000"),
			true, TEXT("source=MovingDoor")},
		{TEXT("Issue"),
			TEXT("Issue: id=7 active=1 rule=SlowTile message=\"Tile slow\" fix=\"Simplify\" source=\"Door\" tile_x=1 tile_y=2"),
			false, TEXT("Tile slow")},
		{TEXT("Info"),
			TEXT("Info: name=Mesh agent=Default cell_size=19.000 active_tiles=12 slow_tile_build_ms=10"),
			false, TEXT("active_tiles=12")},
	};

	for (int32 CaseIndex = 0; CaseIndex < UE_ARRAY_COUNT(Cases); ++CaseIndex)
	{
		const FRowCase& Entry = Cases[CaseIndex];
		Model.AppendNavigationEvent(MakeRowEvent(501, 1. + CaseIndex, Entry.RawText));
		const FNavigationEventRow& Indexed = *Model.GetEvents().Last();
		const FNavigationStateEvent* const Decoded = Indexed.GetDecodedRow();
		if (!TestNotNull(FString::Printf(TEXT("%s decodes"), Entry.Name), Decoded))
		{
			continue;
		}

		TestEqual(FString::Printf(TEXT("%s message retention matches kind"), Entry.Name),
			Decoded->Message.IsEmpty(), Entry.bExpectMessageDropped);

		FNavigationEventRow RawCopied;
		RawCopied.ObjectId = Indexed.ObjectId;
		RawCopied.WorldId = Indexed.WorldId;
		RawCopied.RecordingTime = Indexed.RecordingTime;
		RawCopied.Kind = Indexed.Kind;
		RawCopied.Message = Entry.RawText;
		FLinearColor IndexedColor = FLinearColor::Black;
		FLinearColor RawColor = FLinearColor::Black;
		TestEqual(FString::Printf(TEXT("%s display text matches raw row"), Entry.Name),
			SNavigationDetails::GetEventDisplayText(Indexed, &IndexedColor),
			SNavigationDetails::GetEventDisplayText(RawCopied, &RawColor));
		TestTrue(FString::Printf(TEXT("%s display color matches raw row"), Entry.Name),
			IndexedColor.Equals(RawColor));

		TArray<TSharedPtr<FNavigationEventRow>> Matched;
		Model.FilterEvents(1, RewindDebugger::FObjectId(501), NAME_None, Entry.SearchToken, Matched);
		TestTrue(FString::Printf(TEXT("%s search token matches via formatted text"), Entry.Name),
			Matched.ContainsByPredicate([&Indexed](const TSharedPtr<FNavigationEventRow>& Row)
			{
				return Row.Get() == &Indexed;
			}));
	}

	// BugHawk 964993 / 964977 / 965518: formatted tile rows preserve baseline=1, build_ms=0.000, and wait_ms=12.000 for search.
	const TArray<TSharedPtr<FNavigationEventRow>>& AllEvents = Model.GetEvents();
	const FNavigationStateEvent* const ZeroBuildDecoded = AllEvents.IsValidIndex(3) ? AllEvents[3]->GetDecodedRow() : nullptr;
	if (TestNotNull(TEXT("Zero-build baseline tile row decoded"), ZeroBuildDecoded))
	{
		const FString ZeroBuildFormatted = ZeroBuildDecoded->FormatRowText();
		TestTrue(TEXT("Formatted tile row preserves baseline=1"), ZeroBuildFormatted.Contains(TEXT("baseline=1")));
		TestTrue(TEXT("Formatted tile row preserves build_ms=0.000"), ZeroBuildFormatted.Contains(TEXT("build_ms=0.000")));
		TestTrue(TEXT("Formatted tile row preserves wait_ms=12.000"), ZeroBuildFormatted.Contains(TEXT("wait_ms=12.000")));
	}

	const FNavigationStateEvent TileEvent = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 10., Cases[2].RawText));
	const FNavigationStateEvent DirtyEvent = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 11., Cases[5].RawText));
	const FNavigationStateEvent InfoEvent = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 12., Cases[7].RawText));
	const FNavigationStateEvent IssueEvent = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 13., Cases[6].RawText));
	const int64 TileTotalBytes = sizeof(FNavigationStateEvent) + TileEvent.GetAllocatedSize();
	const int64 DirtyTotalBytes = sizeof(FNavigationStateEvent) + DirtyEvent.GetAllocatedSize();
	const int64 InfoTotalBytes = sizeof(FNavigationStateEvent) + InfoEvent.GetAllocatedSize();
	const int64 IssueTotalBytes = sizeof(FNavigationStateEvent) + IssueEvent.GetAllocatedSize();
	TMap<uint8, FString> HashAreas;
	TMap<uint8, uint32> HashSupportedAgents;
	TMap<FName, double> HashSettings;
	TSortedMap<uint8, FString> SortedAreas;
	TSortedMap<uint8, uint32> SortedSupportedAgents;
	TSortedMap<FName, double, FDefaultAllocator, FNameFastLess> SortedSettings;
	for (uint8 Index = 0; Index < 8; ++Index)
	{
		const FString AreaName = FString::Printf(TEXT("Area_%u"), Index);
		HashAreas.Add(Index, AreaName);
		SortedAreas.Add(Index, AreaName);
		HashSupportedAgents.Add(Index, 1u << Index);
		SortedSupportedAgents.Add(Index, 1u << Index);
		const FName Key(*FString::Printf(TEXT("Setting_%u"), Index));
		HashSettings.Add(Key, static_cast<double>(Index));
		SortedSettings.Add(Key, static_cast<double>(Index));
	}
	HashAreas.Shrink();
	HashSupportedAgents.Shrink();
	HashSettings.Shrink();
	SortedAreas.Shrink();
	SortedSupportedAgents.Shrink();
	SortedSettings.Shrink();
	const int64 TMapAreasBytes = sizeof(HashAreas) + HashAreas.GetAllocatedSize()
		+ sizeof(HashSupportedAgents) + HashSupportedAgents.GetAllocatedSize()
		+ sizeof(HashSettings) + HashSettings.GetAllocatedSize();
	const int64 TSortedMapAreasBytes = sizeof(SortedAreas) + SortedAreas.GetAllocatedSize()
		+ sizeof(SortedSupportedAgents) + SortedSupportedAgents.GetAllocatedSize()
		+ sizeof(SortedSettings) + SortedSettings.GetAllocatedSize();
	AddInfo(FString::Printf(
		TEXT("CompactEventStorage sizeof=%llu DirtyPayload=%llu RarePayload=%llu TileTotal=%lld DirtyTotal=%lld InfoTotal=%lld IssueTotal=%lld PopulatedThreeTMaps=%lld PopulatedThreeTSortedMaps=%lld"),
		static_cast<uint64>(sizeof(FNavigationStateEvent)),
		static_cast<uint64>(sizeof(FNavigationStateEventDirtyPayload)),
		static_cast<uint64>(sizeof(FNavigationStateEventRarePayload)),
		TileTotalBytes, DirtyTotalBytes, InfoTotalBytes, IssueTotalBytes,
		TMapAreasBytes, TSortedMapAreasBytes));
	TestNull(TEXT("Tile events allocate no dirty payload"), TileEvent.DirtyPayload.Get());
	TestNull(TEXT("Tile events allocate no rare payload"), TileEvent.RarePayload.Get());
	TestTrue(TEXT("FNavigationStateEvent compacts mutually exclusive payloads via TVariant"),
		sizeof(FNavigationStateEvent) <= 192);
	TestNotNull(TEXT("Dirty events allocate only the dirty payload"), DirtyEvent.DirtyPayload.Get());
	TestNull(TEXT("Dirty events allocate no rare payload"), DirtyEvent.RarePayload.Get());
	TestTrue(TEXT("Populated TSortedMap footprint beats TMap for the three info maps"), TSortedMapAreasBytes < TMapAreasBytes);
	// Target C: repeated Dirty Source/SourcePath strings share one interned allocation across decoded events.
	const FNavigationStateEvent DirtyEventA = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 14., Cases[5].RawText));
	const FNavigationStateEvent DirtyEventB = FNavigationStateModel::DecodeRecordedEvent(MakeRowEvent(501, 15., Cases[5].RawText));
	TestEqual(TEXT("Repeated Dirty events share the exact Source pointer"), &DirtyEventA.GetSource(), &DirtyEventB.GetSource());
	TestEqual(TEXT("Repeated Dirty events share the exact SourcePath pointer"), &DirtyEventA.GetSourcePath(), &DirtyEventB.GetSourcePath());
	if (TestNotNull(TEXT("Decoded DirtyEventA owns a DirtyPayload"), DirtyEventA.DirtyPayload.Get()))
	{
		TestEqual(TEXT("Decoded Dirty payload owns zero per-event Source/SourcePath heap bytes"),
			static_cast<int64>(DirtyEventA.DirtyPayload->Source.GetAllocatedSize() + DirtyEventA.DirtyPayload->SourcePath.GetAllocatedSize()), int64(0));
		int64 Uninterned1000Bytes = 0;
		int64 Interned1000Bytes = 0;
		for (int32 Index = 0; Index < 1000; ++Index)
		{
			Uninterned1000Bytes += DirtyEventA.GetSource().GetAllocatedSize() + DirtyEventA.GetSourcePath().GetAllocatedSize();
			Interned1000Bytes += DirtyEventA.DirtyPayload->Source.GetAllocatedSize() + DirtyEventA.DirtyPayload->SourcePath.GetAllocatedSize();
		}
		AddInfo(FString::Printf(
			TEXT("DirtySourceInterning Uninterned1000=%lld Interned1000=%lld"),
			Uninterned1000Bytes, Interned1000Bytes));
		TestTrue(TEXT("Interning eliminates repeated Dirty source heap allocations"), Interned1000Bytes == 0 && Uninterned1000Bytes > 0);
	}
	TestTrue(TEXT("Compact FNavigationStateEvent struct is under 260 bytes"), sizeof(FNavigationStateEvent) < 260);
	TestTrue(TEXT("Compact Tile event total bytes are under 260 bytes"), TileTotalBytes < 260);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationKeyframeBudgetScrubTest,
	"System.Navigation.Insights.Rewind.State.KeyframeBudgetScrub15Min",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationKeyframeBudgetScrubTest::RunTest(const FString& Parameters)
{
	// Synthetic 15-minute session (900 s) with 5,000 initial baseline tiles and ongoing tile + dirty traffic,
	// comparing unbounded keyframes (128 slots, no byte cap) against the default 32 MiB byte budget.
	auto BuildSession = [](FNavigationStateModel& Model)
	{
		constexpr int32 InitialTiles = 5000;
		for (int32 Index = 0; Index < InitialTiles; ++Index)
		{
			FNavigationStateEvent Tile;
			Tile.NavDataId = 501;
			Tile.Time = 0.5;
			Tile.Kind = ENavigationRecordKind::Tiles;
			Tile.TileState = ENavigationTileState::Rebuilt;
			Tile.Tile = {Index % 100, Index / 100, 0};
			Tile.SetBounds(FBox(FVector((Index % 100) * 100., (Index / 100) * 100., 0.),
				FVector(((Index % 100) + 1) * 100., ((Index / 100) + 1) * 100., 100.)));
			Tile.BuildMilliseconds = 1.5f;
			Tile.bRow = true;
			Model.Append(MoveTemp(Tile));
		}
		for (int32 Second = 1; Second <= 900; ++Second)
		{
			const int32 TileIdx = Second % InitialTiles;
			const int32 TileX = TileIdx % 100;
			const int32 TileY = TileIdx / 100;
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 501;
			Dirty.Time = static_cast<double>(Second) - 0.1;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.SetBounds(FBox(FVector(TileX * 100., TileY * 100., 0.),
				FVector((TileX + 1) * 100., (TileY + 1) * 100., 100.)));
			FNavigationStateEventDirtyPayload& Payload = Dirty.GetOrAddDirtyPayload();
			Payload.InternedSource = FNavigationStateModel::InternString(TEXT("WolfPawn"));
			Payload.InternedSourcePath = FNavigationStateModel::InternString(TEXT("/Game/Map.Map:PersistentLevel.WolfPawn"));
			Payload.DirtySequence = static_cast<uint64>(Second);
			Payload.TileMarks = 1;
			Payload.MarkedTiles = {FIntPoint(TileX, TileY)};
			Dirty.bRow = true;
			Model.Append(MoveTemp(Dirty));

			FNavigationStateEvent Rebuilt;
			Rebuilt.NavDataId = 501;
			Rebuilt.Time = static_cast<double>(Second);
			Rebuilt.Kind = ENavigationRecordKind::Tiles;
			Rebuilt.TileState = ENavigationTileState::Rebuilt;
			Rebuilt.Tile = {TileX, TileY, 0};
			Rebuilt.SetBounds(FBox(FVector(TileX * 100., TileY * 100., 0.),
				FVector((TileX + 1) * 100., (TileY + 1) * 100., 100.)));
			Rebuilt.BuildMilliseconds = 2.0f;
			Rebuilt.bRow = true;
			Model.Append(MoveTemp(Rebuilt));
		}
	};

	const double ScrubTimes[] = {10., 100., 250., 450., 650., 850., 900., 50., 300., 600., 880., 150., 750., 500.};

	FNavigationStateModel Unbounded;
	Unbounded.SetKeyframeByteBudget(0);
	BuildSession(Unbounded);
	FNavigationCursorState UnboundedState;
	for (const double Time : ScrubTimes)
	{
		Unbounded.ReadAt(Time, 1., UnboundedState);
	}
	const FNavigationStateMemoryStats UnboundedStats = Unbounded.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	const double UnboundedSeekStart = FPlatformTime::Seconds();
	for (const double Time : ScrubTimes)
	{
		Unbounded.ReadAt(Time, 1., UnboundedState);
	}
	const double UnboundedSeekMs = (FPlatformTime::Seconds() - UnboundedSeekStart) * 1000. / UE_ARRAY_COUNT(ScrubTimes);

	FNavigationStateModel Bounded;
	BuildSession(Bounded);
	FNavigationCursorState BoundedState;
	for (const double Time : ScrubTimes)
	{
		Bounded.ReadAt(Time, 1., BoundedState);
	}
	const FNavigationStateMemoryStats BoundedStats = Bounded.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	const double BoundedSeekStart = FPlatformTime::Seconds();
	for (const double Time : ScrubTimes)
	{
		Bounded.ReadAt(Time, 1., BoundedState);
	}
	const double BoundedSeekMs = (FPlatformTime::Seconds() - BoundedSeekStart) * 1000. / UE_ARRAY_COUNT(ScrubTimes);

	// Verify exact state equivalence at an early, mid, and late timestamp.
	const double VerifyTimes[] = {10., 450., 900.};
	for (const double Time : VerifyTimes)
	{
		Unbounded.ReadAt(Time, 1., UnboundedState);
		Bounded.ReadAt(Time, 1., BoundedState);
		const FNavigationCursorMesh* const UMesh = UnboundedState.Meshes.Find(501);
		const FNavigationCursorMesh* const BMesh = BoundedState.Meshes.Find(501);
		if (TestNotNull(TEXT("Unbounded mesh present"), UMesh) && TestNotNull(TEXT("Bounded mesh present"), BMesh))
		{
			TestEqual(TEXT("Bounded keyframe scrub preserves exact tile count"), BMesh->Tiles.Num(), UMesh->Tiles.Num());
			TestEqual(TEXT("Bounded keyframe scrub preserves exact dirty request count"), BMesh->DirtyRequests.Num(), UMesh->DirtyRequests.Num());
		}
	}

	AddInfo(FString::Printf(
		TEXT("KeyframeBudgetScrub15Min UnboundedCount=%lld UnboundedBytes=%lld UnboundedSeekMs=%.3f BoundedCount=%lld BoundedBytes=%lld BoundedSeekMs=%.3f Budget=%lld"),
		UnboundedStats.KeyframeCount, UnboundedStats.KeyframeBytes, UnboundedSeekMs,
		BoundedStats.KeyframeCount, BoundedStats.KeyframeBytes, BoundedSeekMs,
		Bounded.GetKeyframeByteBudget()));
	TestTrue(TEXT("Byte-budgeted keyframes stay within budget plus one keyframe margin"),
		BoundedStats.KeyframeBytes <= Bounded.GetKeyframeByteBudget() + 4ll * 1024ll * 1024ll);
	// With 8x8 COW tile chunk sharing, even the 113-keyframe unbounded cache stays well below the 32 MiB budget
	// (~132 MiB before sharing -> ~20 MiB after sharing), so verify it dropped far below the unshared ~120 MiB baseline.
	TestTrue(TEXT("COW tile chunk sharing cuts 15-min unbounded keyframe memory well below 48 MiB"),
		UnboundedStats.KeyframeBytes < 48ll * 1024ll * 1024ll);
	TestTrue(TEXT("Inline RecentBuildMilliseconds uses zero per-tile heap allocations"),
		BoundedState.Meshes.Contains(501)
		&& BoundedState.Meshes[501].Tiles.Contains(FNavigationTileKey{1, 0, 0})
		&& BoundedState.Meshes[501].Tiles[FNavigationTileKey{1, 0, 0}].RecentBuildMilliseconds.GetAllocatedSize() == 0);

	// BugHawk 965519: EstimateStateBytes must count nested dirty-request allocations (MarkedTiles,
	// MarkedColumnLookup, RebuiltTiles, ProvisionalRebuiltTiles, Source, SourcePath) so eviction triggers.
	{
		FNavigationStateModel NestedModel;
		const FString LongSource = FString::ChrN(512, TEXT('S'));
		const FString LongPath = FString::ChrN(1024, TEXT('P'));
		TArray<FIntPoint> ManyTiles;
		ManyTiles.Reserve(256);
		for (int32 TileIndex = 0; TileIndex < 256; ++TileIndex)
		{
			ManyTiles.Add(FIntPoint(TileIndex % 16, TileIndex / 16));
		}
		for (int32 RequestIndex = 0; RequestIndex < 20; ++RequestIndex)
		{
			FNavigationStateEvent Dirty;
			Dirty.NavDataId = 701;
			Dirty.Time = static_cast<double>(RequestIndex + 1) * 2.0;
			Dirty.Kind = ENavigationRecordKind::Dirty;
			Dirty.SetBounds(FBox(FVector(0., 0., 0.), FVector(1600., 1600., 100.)));
			FNavigationStateEventDirtyPayload& Payload = Dirty.GetOrAddDirtyPayload();
			Payload.InternedSource = FNavigationStateModel::InternString(LongSource);
			Payload.InternedSourcePath = FNavigationStateModel::InternString(LongPath);
			Payload.DirtySequence = static_cast<uint64>(RequestIndex + 1);
			Payload.TileMarks = ManyTiles.Num();
			Payload.MarkedTiles = ManyTiles;
			Dirty.bRow = true;
			NestedModel.Append(MoveTemp(Dirty));

			// Partially rebuild half the columns so RebuiltTiles and ProvisionalRebuiltTiles also allocate.
			for (int32 TileIndex = 0; TileIndex < 64; ++TileIndex)
			{
				FNavigationStateEvent Rebuilt;
				Rebuilt.NavDataId = 701;
				Rebuilt.Time = static_cast<double>(RequestIndex + 1) * 2.0 + 0.05;
				Rebuilt.Kind = ENavigationRecordKind::Tiles;
				Rebuilt.TileState = ENavigationTileState::Rebuilt;
				Rebuilt.Tile = {TileIndex % 16, TileIndex / 16, 0};
				Rebuilt.SetBounds(FBox(FVector((TileIndex % 16) * 100., (TileIndex / 16) * 100., 0.),
					FVector(((TileIndex % 16) + 1) * 100., ((TileIndex / 16) + 1) * 100., 100.)));
				Rebuilt.BuildMilliseconds = 100.f; // BuildStarted < Dirty.Time -> populates ProvisionalRebuiltTiles.
				Rebuilt.bRow = true;
				NestedModel.Append(MoveTemp(Rebuilt));
			}
		}

		// Measure one full state's nested dirty-request allocations against EstimateStateBytes.
		NestedModel.SetKeyframeByteBudget(0);
		FNavigationCursorState FullState;
		NestedModel.ReadAt(50.0, 1.0, FullState);
		const FNavigationCursorMesh* const NestedMesh = FullState.Meshes.Find(701);
		if (TestNotNull(TEXT("Nested dirty request mesh present"), NestedMesh))
		{
			int64 RequestNestedBytes = 0;
			for (const FNavigationDirtyRequest& Request : NestedMesh->DirtyRequests)
			{
				RequestNestedBytes += Request.GetAllocatedSize();
			}
			const int64 EstimatedBytes = FNavigationStateModel::EstimateStateBytes(FullState);
			TestTrue(TEXT("Nested dirty requests own substantial heap memory"), RequestNestedBytes > 100 * 1024);
			TestTrue(TEXT("EstimateStateBytes includes all nested dirty-request allocations"),
				EstimatedBytes >= RequestNestedBytes + static_cast<int64>(NestedMesh->DirtyRequests.GetAllocatedSize()));

			// Set budget to ~2.5x one full state so caching 20 keyframes must trigger eviction.
			const int64 TightBudget = EstimatedBytes * 2 + EstimatedBytes / 2;
			NestedModel.SetKeyframeByteBudget(TightBudget);
			NestedModel.ReadAt(1.0, 2.0, FullState); // Reset keyframes for new interval=2.0.
			for (int32 RequestIndex = 0; RequestIndex < 20; ++RequestIndex)
			{
				NestedModel.ReadAt(static_cast<double>(RequestIndex + 1) * 2.0 + 0.5, 2.0, FullState);
			}
			const FNavigationStateMemoryStats TightStats = NestedModel.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
			TestTrue(TEXT("Tight keyframe budget evicts keyframes driven by nested dirty-request bytes"),
				TightStats.KeyframeCount < 10 && TightStats.KeyframeBytes <= TightBudget + EstimatedBytes);
		}
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationKeyframeThinningOddBaseAccountingTest,
	"System.Navigation.Insights.Rewind.State.KeyframeThinningOddBaseAccounting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationKeyframeThinningOddBaseAccountingTest::RunTest(const FString& Parameters)
{
	// Regression for BugHawk 967019: with 128 cached keyframes, capturing a new keyframe based on an odd-indexed
	// base (index 127) triggers every-other-frame thinning that removes index 127. A chunk modified at step 127
	// and unchanged at step 128 is owned ONLY by index 127 and the new keyframe; CachedKeyframeBytes must equal
	// the exact deduplicated unique-chunk bytes held across all remaining keyframes after thinning.
	FNavigationStateModel ThinModel;
	ThinModel.SetKeyframeByteBudget(0); // Exercise the 128-keyframe thinning path directly.
	for (int32 TileIndex = 0; TileIndex < 64; ++TileIndex)
	{
		FNavigationStateEvent InitTile;
		InitTile.NavDataId = 801;
		InitTile.Time = 0.0;
		InitTile.Kind = ENavigationRecordKind::Tiles;
		InitTile.TileState = ENavigationTileState::Rebuilt;
		InitTile.Tile = { (TileIndex / 8) * 8, TileIndex % 8, 0 };
		InitTile.BuildMilliseconds = 1.0f;
		InitTile.bRow = true;
		ThinModel.Append(MoveTemp(InitTile));
	}
	for (int32 Step = 1; Step <= 140; ++Step)
	{
		FNavigationStateEvent Delta;
		Delta.NavDataId = 801;
		Delta.Time = static_cast<double>(Step) * 1.0;
		Delta.Kind = ENavigationRecordKind::Tiles;
		Delta.TileState = ENavigationTileState::Rebuilt;
		// At step 127 (odd base), mutate chunk (1,0) so that chunk is unique to keyframe 127; at step 128,
		// mutate chunk (0,0) so the new keyframe shares chunk (1,0) exclusively with the thinned base 127.
		Delta.Tile = (Step == 127) ? FNavigationTileKey{ 8, 0, 0 } : FNavigationTileKey{ 0, Step % 8, 0 };
		Delta.BuildMilliseconds = 1.5f;
		Delta.bRow = true;
		ThinModel.Append(MoveTemp(Delta));
	}
	FNavigationCursorState ThinState;
	// Build exactly 128 keyframes (indices 0..127), so index 127 is odd.
	ThinModel.ReadAt(127.5, 1.0, ThinState);
	TestEqual(TEXT("Pre-thinning cache holds 128 keyframes"), ThinModel.GetKeyframeCount(), 128);
	// Advance to t=128.5: base keyframe is index 127 (odd), so thinning removes it while the new keyframe
	// retains the shared pointer to chunk (1,0) created at step 127.
	ThinModel.ReadAt(128.5, 1.0, ThinState);
	TestTrue(TEXT("Thinning reduced keyframe count below 128"), ThinModel.GetKeyframeCount() < 128);
	const FNavigationStateMemoryStats ThinStats = ThinModel.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	TestEqual(TEXT("CachedKeyframeBytes matches exact unique-chunk bytes after odd-base thinning"),
		ThinModel.GetCachedKeyframeBytes(), ThinStats.KeyframeBytes);
	// Continue to t=140.5 and verify budget accounting stays exact.
	ThinModel.ReadAt(140.5, 1.0, ThinState);
	const FNavigationStateMemoryStats FinalThinStats = ThinModel.GetMemoryStats(FNavigationStateMemoryStats::ESharedPayloads::Exclude);
	TestEqual(TEXT("CachedKeyframeBytes stays exact after subsequent captures"),
		ThinModel.GetCachedKeyframeBytes(), FinalThinStats.KeyframeBytes);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPipelineStageCostTest,
	"System.Navigation.Insights.Rewind.Perf.PipelineStageCost",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPipelineStageCostTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// Synthetic per-stage benchmark matching a 15-min mix: 80% Tiles, 15% Dirty (repeated sources), 5% Info/Issue.
	constexpr int32 TotalEvents = 10000;
	TArray<FString> RawRows;
	RawRows.Reserve(TotalEvents);
	for (int32 Index = 0; Index < TotalEvents; ++Index)
	{
		const int32 Mod = Index % 20;
		if (Mod < 16)
		{
			RawRows.Add(FString::Printf(
				TEXT("Tiles: x=%d y=%d layer=0 state=Rebuilt baseline=0 z_known=1 min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000 build_ms=1.250 wait_ms=0.500 invoker=0 cancelled=0 requeued=0"),
				Index % 64, (Index / 64) % 64));
		}
		else if (Mod < 19)
		{
			RawRows.Add(FString::Printf(
				TEXT("Dirty: sequence=%d source=\"WolfPawn_%d\" source_path=\"/Game/Map.Map:PersistentLevel.WolfPawn_%d\" flags=3 tile_marks=1 spawned=1 marked_tiles=\"%d:%d\" min_x=0.000 min_y=0.000 min_z=0.000 max_x=100.000 max_y=100.000 max_z=100.000"),
				Index, Index % 20, Index % 20, Index % 64, (Index / 64) % 64));
		}
		else
		{
			RawRows.Add(TEXT("Info: name=Mesh agent=Default cell_size=19.000 active_tiles=5000 slow_tile_build_ms=10"));
		}
	}

	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("PipelineStageCost"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);

	// Stage 1: Provider append + DecodeRecordedEvent (runs on trace analysis thread in live sessions).
	const double ProviderStart = FPlatformTime::Seconds();
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		for (int32 Index = 0; Index < TotalEvents; ++Index)
		{
			Provider->Append(MakeRowEvent(501, 1. + Index * 0.001, *RawRows[Index]));
		}
	}
	const double ProviderMs = (FPlatformTime::Seconds() - ProviderStart) * 1000.;

	// Stage 2: ReadModel::Refresh (runs on game thread in ProviderRead / ModelRefresh slots).
	FNavigationEventReadModel Model;
	Model.SetSession(Session);
	Model.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	const double RefreshStart = FPlatformTime::Seconds();
	Model.Refresh(Session, Model.GetSessionGeneration());
	const double RefreshMs = (FPlatformTime::Seconds() - RefreshStart) * 1000.;
	const int64 LazyReadModelBytes = Model.GetAllocatedSize();

	// Stage 3: FormatRowText on demand (only called for visible UI rows / search).
	const double FormatStart = FPlatformTime::Seconds();
	int64 FormattedChars = 0;
	for (const TSharedPtr<FNavigationEventRow>& Row : Model.GetEvents())
	{
		FormattedChars += Row->GetMessage().Len();
	}
	const double FormatMs = (FPlatformTime::Seconds() - FormatStart) * 1000.;

	// Stage 4: Keyframe capture + scrub ReadAt across the whole timeline.
	FNavigationCursorState State;
	const double ScrubStart = FPlatformTime::Seconds();
	Model.StateModel.ReadAt(1. + TotalEvents * 0.001, 1., State);
	const double ScrubMs = (FPlatformTime::Seconds() - ScrubStart) * 1000.;

	AddInfo(FString::Printf(
		TEXT("PipelineStageCost Events=%d ProviderDecodeUsPerEvent=%.3f ReadModelRefreshUsPerEvent=%.3f FormatRowUsPerEvent=%.3f FullScrubCaptureMs=%.3f KeyframeCount=%d FormattedChars=%lld StateEventSize=%llu EventRowSize=%llu LazyReadModelBytes=%lld ReadModelBytes=%lld ProviderBytes=%lld"),
		TotalEvents,
		(ProviderMs * 1000.) / TotalEvents,
		(RefreshMs * 1000.) / TotalEvents,
		(FormatMs * 1000.) / TotalEvents,
		ScrubMs,
		Model.StateModel.GetKeyframeCount(),
		FormattedChars,
		static_cast<uint64>(sizeof(FNavigationStateEvent)),
		static_cast<uint64>(sizeof(FNavigationEventRow)),
		LazyReadModelBytes,
		Model.GetAllocatedSize(),
		Model.GetProviderAllocatedSize()));
	TestEqual(TEXT("All synthetic events indexed by read model"), Model.GetEvents().Num(), TotalEvents);
	TestTrue(TEXT("Formatted text produced non-empty output"), FormattedChars > 0);
	TestTrue(TEXT("EventRow avoids duplicating Tile and Bounds inline"), sizeof(FNavigationEventRow) <= 112);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationFastDecodeAndRowAccessorTest,
	"System.Navigation.Insights.Rewind.ReadModel.FastDecodeAndRowAccessors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationFastDecodeAndRowAccessorTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	// Verify zero-allocation Tiles and Dirty fast-path decoders preserve every field, escape sequence, and bounds edge case.
	FNavigationStateEvent TileDecoded;
	const FString TileRow = TEXT("Tiles: x=-3 y=14 layer=2 state=Rebuilt baseline=1 z_known=1 min_x=-10.500 min_y=20.250 min_z=30.000 max_x=110.500 max_y=120.250 max_z=130.000 build_ms=4.250 wait_ms=1.750 invoker=0 cancelled=0 requeued=1");
	if (TestTrue(TEXT("Tiles fast decoder accepts valid row"), FNavigationStateModel::DecodeRow(701, 5.0, TileRow, TileDecoded)))
	{
		TestEqual(TEXT("Tile X"), TileDecoded.Tile.X, -3);
		TestEqual(TEXT("Tile Y"), TileDecoded.Tile.Y, 14);
		TestEqual(TEXT("Tile Layer"), TileDecoded.Tile.Layer, 2);
		TestTrue(TEXT("Tile State Rebuilt"), TileDecoded.TileState == ENavigationTileState::Rebuilt);
		TestTrue(TEXT("Tile Baseline flag"), TileDecoded.bTileBaseline != 0);
		TestFalse(TEXT("Tile bClearBounds false when z_known=1"), TileDecoded.bClearBounds != 0);
		TestTrue(TEXT("Tile Bounds valid"), TileDecoded.HasValidBounds());
		TestEqual(TEXT("Tile Bounds Min X"), TileDecoded.GetBounds().Min.X, -10.5);
		TestEqual(TEXT("Tile Bounds Max Y"), TileDecoded.GetBounds().Max.Y, 120.25);
		TestEqual(TEXT("Tile BuildMs"), TileDecoded.BuildMilliseconds, 4.25f);
		TestEqual(TEXT("Tile WaitMs"), TileDecoded.WaitMilliseconds, 1.75f);
		TestTrue(TEXT("Tile Requeued set and true"), TileDecoded.Requeued.IsSet() && TileDecoded.Requeued.GetValue());
	}

	FNavigationStateEvent InvertedTile;
	TestTrue(TEXT("Inverted bounds stay invalid on Tiles"),
		FNavigationStateModel::DecodeRow(701, 6.0, TEXT("Tiles: x=1 y=2 layer=0 state=Rebuilt z_known=1 min_x=50 max_x=10 min_y=0 max_y=10 min_z=0 max_z=10"), InvertedTile));
	TestFalse(TEXT("Inverted bounds rejected"), InvertedTile.HasValidBounds());

	FNavigationStateEvent DirtyDecoded;
	const FString DirtyRow = TEXT("Dirty: sequence=99 source=\"Door \\\"A\\\"\" source_path=\"/Game/Map.Door_A\" flags=5 tile_marks=3 spawned=1 marked_tiles=\"1:2,-3:4,1:2\" min_x=1.0 min_y=2.0 min_z=3.0 max_x=4.0 max_y=5.0 max_z=6.0");
	if (TestTrue(TEXT("Dirty fast decoder accepts escaped quoted strings"), FNavigationStateModel::DecodeRow(701, 7.0, DirtyRow, DirtyDecoded)))
	{
		TestEqual(TEXT("Dirty sequence"), DirtyDecoded.GetDirtySequence(), uint64(99));
		TestEqual(TEXT("Dirty unescaped source"), DirtyDecoded.GetSource(), FString(TEXT("Door \"A\"")));
		TestEqual(TEXT("Dirty source_path"), DirtyDecoded.GetSourcePath(), FString(TEXT("/Game/Map.Door_A")));
		TestEqual(TEXT("Dirty flags"), static_cast<int32>(DirtyDecoded.GetDirtyFlags()), 5);
		TestEqual(TEXT("Dirty tile_marks"), DirtyDecoded.GetTileMarks(), 3);
		TestTrue(TEXT("Dirty spawned"), DirtyDecoded.bSpawnedAtRuntime != 0);
		TestEqual(TEXT("Dirty marked_tiles deduplicates"), DirtyDecoded.GetMarkedTiles().Num(), 2);
		TestTrue(TEXT("Dirty marked_tiles preserves coordinates"),
			DirtyDecoded.GetMarkedTiles().Contains(FIntPoint(1, 2)) && DirtyDecoded.GetMarkedTiles().Contains(FIntPoint(-3, 4)));
		TestTrue(TEXT("Dirty bounds valid"), DirtyDecoded.HasValidBounds());
	}
	TestTrue(TEXT("FNavigationStateEvent keeps Bounds out of inline struct"), sizeof(FNavigationStateEvent) <= 136);

	// Verify FNavigationEventRow::GetTile / GetBounds delegate cleanly to the shared event and handle null events.
	FNavigationEventReadModel Model;
	Model.AppendNavigationEvent(MakeRowEvent(701, 5.0, *TileRow));
	if (TestEqual(TEXT("Read model indexed one tile row"), Model.GetEvents().Num(), 1))
	{
		const FNavigationEventRow& Row = *Model.GetEvents()[0];
		TestTrue(TEXT("Row GetTile matches decoded tile"), Row.GetTile() == FNavigationTileKey{-3, 14, 2});
		TestTrue(TEXT("Row GetBounds matches decoded bounds"), Row.GetBounds().IsValid && Row.GetBounds().Min.X == -10.5);
	}

	FNavigationEventRow DividerRow;
	TestTrue(TEXT("Divider row GetTile returns default"), DividerRow.GetTile() == FNavigationTileKey{0, 0, 0});
	TestFalse(TEXT("Divider row GetBounds is invalid"), DividerRow.GetBounds().IsValid != 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathfindingRecordPackingTest,
	"System.Navigation.Insights.Rewind.ReadModel.PathfindingRecordPacking",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathfindingRecordPackingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::Tests;

	// Build a realistic pathfinding record: 32 points, 200 corridor polygons across 4 areas/flags runs, float-exact and non-float-exact costs.
	auto MakeRichRecord = [](uint64 Id, bool bExactFloatCosts, bool bHasFlags, const TCHAR* CallerLabel)
	{
		FPathfindingRecord Record;
		Record.Id = Id;
		Record.OwnerId = 7;
		Record.NavDataId = 8;
		Record.WorldId = 9;
		Record.PathId = 10;
		Record.Revision = 2;
		Record.RecordingTime = 12.5 + static_cast<double>(Id) * 0.1;
		Record.DurationSeconds = 0.002;
		Record.Start = FVector(123456.7890123, -987654.3210987, 42.125);
		Record.End = FVector(223456.7890123, -887654.3210987, 50.5);
		Record.CallerResultLabel = CallerLabel;
		Record.bPartial = true;

		constexpr int32 PointCount = 32;
		Record.Points.Reserve(PointCount);
		for (int32 Index = 0; Index < PointCount; ++Index)
		{
			FPathfindingPoint Point;
			Point.Location = FVector(123456.7890123 + Index * 112.3456789, -987654.3210987 + Index * 45.6789012, 42.125 + Index * 0.25);
			Point.Polygon = 0x1000000000000ULL + static_cast<uint64>(Index * 3);
			Point.Link = Index == 10 ? 0xABCDEF1234ULL : 0;
			Point.Flags = Index == 10 ? 0x00010004u : 0u;
			Record.Points.Add(Point);
		}

		constexpr int32 CorridorCount = 200;
		Record.Diagnostics.bHasCorridorFlags = bHasFlags;
		Record.Diagnostics.Corridor.Reserve(CorridorCount);
		Record.Diagnostics.CorridorAreas.Reserve(CorridorCount);
		Record.Diagnostics.CorridorFlags.Reserve(CorridorCount);
		Record.Diagnostics.CorridorCosts.Reserve(CorridorCount);
		for (int32 Index = 0; Index < CorridorCount; ++Index)
		{
			Record.Diagnostics.Corridor.Add(0x1000000000000ULL + static_cast<uint64>(Index));
			Record.Diagnostics.CorridorAreas.Add(static_cast<uint8>(Index < 120 ? 1 : Index < 180 ? 4 : 63));
			Record.Diagnostics.CorridorFlags.Add(static_cast<uint16>(Index < 150 ? 1 : 0x8001));
			Record.Diagnostics.CorridorCosts.Add(bExactFloatCosts
				? static_cast<double>(static_cast<float>(Index * 1.25f))
				: (static_cast<double>(Index) + 0.1234567890123));
		}
		return Record;
	};

	const FPathfindingRecord OriginalFloat = MakeRichRecord(1, true, true, TEXT("MoveFailedBlocked"));
	const int64 UnpackedBytes = FNavigationStateMemoryStats::GetPathfindingRecordBytes(OriginalFloat);
	FPathfindingRecord PackedFloat = OriginalFloat;
	PackPathfindingRecord(PackedFloat);
	const int64 PackedBytes = FNavigationStateMemoryStats::GetPathfindingRecordBytes(PackedFloat);
	AddInfo(FString::Printf(TEXT("PathfindingRecordPacking (32 pts, 200 corridor, float-exact costs): Unpacked=%lld B -> Packed=%lld B (%.1f%% reduction)"),
		UnpackedBytes, PackedBytes, 100. * (1. - static_cast<double>(PackedBytes) / static_cast<double>(UnpackedBytes))));
	TestTrue(TEXT("Packing reduces record bytes significantly"), PackedBytes < UnpackedBytes / 2);
	TestTrue(TEXT("Packed points flag set"), PackedFloat.IsPointsPacked());
	TestTrue(TEXT("Packed corridor flag set"), PackedFloat.Diagnostics.IsCorridorPacked());
	TestEqual(TEXT("Point count matches"), PackedFloat.GetPointCount(), OriginalFloat.Points.Num());
	TestEqual(TEXT("Corridor count matches"), PackedFloat.Diagnostics.GetCorridorCount(), OriginalFloat.Diagnostics.Corridor.Num());
	TestEqual(TEXT("Last point location matches full double precision"), PackedFloat.GetLastPointLocation(), OriginalFloat.Points.Last().Location);

	TArray<FPathfindingPoint> UnpackedPoints;
	UnpackPathfindingPoints(PackedFloat, UnpackedPoints);
	if (TestEqual(TEXT("Unpacked point count matches"), UnpackedPoints.Num(), OriginalFloat.Points.Num()))
	{
		for (int32 Index = 0; Index < UnpackedPoints.Num(); ++Index)
		{
			TestEqual(TEXT("Point location round-trips bit-exact"), UnpackedPoints[Index].Location, OriginalFloat.Points[Index].Location);
			TestEqual(TEXT("Point polygon round-trips"), UnpackedPoints[Index].Polygon, OriginalFloat.Points[Index].Polygon);
			TestEqual(TEXT("Point link round-trips"), UnpackedPoints[Index].Link, OriginalFloat.Points[Index].Link);
			TestEqual(TEXT("Point flags round-trips"), UnpackedPoints[Index].Flags, OriginalFloat.Points[Index].Flags);
		}
	}

	FUnpackedPathfindingCorridor UnpackedCorridor;
	UnpackPathfindingCorridor(PackedFloat.Diagnostics, UnpackedCorridor);
	TestTrue(TEXT("Corridor refs round-trip"), UnpackedCorridor.Corridor == OriginalFloat.Diagnostics.Corridor);
	TestTrue(TEXT("Corridor areas round-trip"), UnpackedCorridor.CorridorAreas == OriginalFloat.Diagnostics.CorridorAreas);
	TestTrue(TEXT("Corridor flags round-trip"), UnpackedCorridor.CorridorFlags == OriginalFloat.Diagnostics.CorridorFlags);
	TestTrue(TEXT("Corridor float-exact costs round-trip bit-exact"), UnpackedCorridor.CorridorCosts == OriginalFloat.Diagnostics.CorridorCosts);

	// Non-float-exact double costs must also round-trip bit-exact.
	const FPathfindingRecord OriginalDouble = MakeRichRecord(2, false, true, TEXT("MoveFailedBlocked"));
	FPathfindingRecord PackedDouble = OriginalDouble;
	PackPathfindingRecord(PackedDouble);
	FUnpackedPathfindingCorridor UnpackedDouble;
	UnpackPathfindingCorridor(PackedDouble.Diagnostics, UnpackedDouble);
	TestTrue(TEXT("Corridor full double costs round-trip bit-exact"), UnpackedDouble.CorridorCosts == OriginalDouble.Diagnostics.CorridorCosts);

	// Provider storage interns CallerResultLabel and packs payloads.
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfinding(OriginalFloat);
		Provider->AppendPathfinding(OriginalDouble);
	}
	{
		TraceServices::FProviderReadScopeLock Read(*Provider);
		const FPathfindingRecord* const First = Provider->FindPathfindingQuery(1);
		const FPathfindingRecord* const Second = Provider->FindPathfindingQuery(2);
		if (TestNotNull(TEXT("First record stored"), First) && TestNotNull(TEXT("Second record stored"), Second))
		{
			TestEqual(TEXT("Interned CallerResultLabel matches"), First->GetCallerResultLabel(), FString(TEXT("MoveFailedBlocked")));
			TestTrue(TEXT("CallerResultLabel inline FString cleared"), First->CallerResultLabel.IsEmpty());
			TestTrue(TEXT("Duplicate CallerResultLabel shares interned storage"),
				First->InternedCallerResultLabel.Get() == Second->InternedCallerResultLabel.Get());
			TestEqual(TEXT("FindPathfindingCorridorIndex finds polygon in packed corridor"),
				FindPathfindingCorridorIndex(First->Diagnostics, OriginalFloat.Diagnostics.Corridor[150]), 150);
			uint8 Area = 0;
			uint16 Flags = 0;
			TestTrue(TEXT("ReadPathfindingCorridorMetadata reads packed area and flags"),
				ReadPathfindingCorridorMetadata(First->Diagnostics, 150, &Area, &Flags));
			TestEqual(TEXT("Packed area matches"), Area, OriginalFloat.Diagnostics.CorridorAreas[150]);
			TestEqual(TEXT("Packed flags match"), Flags, OriginalFloat.Diagnostics.CorridorFlags[150]);
		}
	}

	// Wire encode of a packed record round-trips back to the original values.
	TArray<uint8> WireBytes;
	EncodePathfindingRecord(PackedFloat, WireBytes);
	FPathfindingRecord WireDecoded;
	if (TestTrue(TEXT("Packed record wire-encodes and decodes"), DecodePathfindingRecord(WireBytes, WireDecoded)))
	{
		TestEqual(TEXT("Wire-decoded points count"), WireDecoded.Points.Num(), OriginalFloat.Points.Num());
		TestTrue(TEXT("Wire-decoded corridor matches"), WireDecoded.Diagnostics.Corridor == OriginalFloat.Diagnostics.Corridor);
		TestTrue(TEXT("Wire-decoded corridor costs match"), WireDecoded.Diagnostics.CorridorCosts == OriginalFloat.Diagnostics.CorridorCosts);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationLazyEventRowTest,
	"System.Navigation.Insights.Rewind.ReadModel.LazyEventRowsMatchEager",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationLazyEventRowTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;

	const TSharedRef<TraceServices::IAnalysisSession> Session =
		TraceServices::CreateAnalysisSession(0, TEXT("LazyEventRows"), nullptr).ToSharedRef();
	const TSharedRef<FNavigationTilesProvider> Provider = MakeShared<FNavigationTilesProvider>();
	Session->AddProvider("NavigationTilesProvider", Provider, Provider);

	{
		TraceServices::FProviderEditScopeLock Edit(*Provider);
		Provider->AppendPathfindingIdentity({8, 501, 1, 0, TEXT("Mesh")});
		Provider->Append(MakeRowEvent(501, 1.0, TEXT("Tiles: x=0 y=0 layer=0 state=Queued z_known=0")));
		Provider->Append(MakeDirtyEvent(501, 2.0, TEXT("Door")));
		Provider->Append(MakeRowEvent(501, 1.5, TEXT("Tiles: x=0 y=0 layer=0 state=Rebuilt z_known=0 build_ms=1.250")));
		UE::Navigation::FPathfindingRecord Query;
		Query.Id = 42;
		Query.OwnerId = 7;
		Query.NavDataId = 8;
		Query.WorldId = 1;
		Query.RecordingTime = 1.75;
		Provider->AppendPathfinding(MoveTemp(Query));
	}

	// Lazy model: Refresh without querying GetEvents() or FilterEvents().
	FNavigationEventReadModel LazyModel;
	LazyModel.SetSession(Session);
	LazyModel.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	LazyModel.Refresh(Session, LazyModel.GetSessionGeneration());
	TestTrue(TEXT("Lazy model defers EventRow materialization"), LazyModel.HasPendingEventRows());
	TestEqual(TEXT("Lazy model has 0 materialized rows before first query"), LazyModel.Events.Num(), 0);
	const int64 LazyBytes = LazyModel.GetAllocatedSize();

	// Eager model: materialize before Refresh so rows are built eagerly on ingestion.
	FNavigationEventReadModel EagerModel;
	EagerModel.SetSession(Session);
	EagerModel.AddMesh({RewindDebugger::FObjectId(501), 1, TEXT("Mesh")});
	EagerModel.GetEvents();
	EagerModel.Refresh(Session, EagerModel.GetSessionGeneration());
	TestFalse(TEXT("Eager model has no pending rows"), EagerModel.HasPendingEventRows());

	const TArray<TSharedPtr<FNavigationEventRow>>& LazyRows = LazyModel.GetEvents();
	const TArray<TSharedPtr<FNavigationEventRow>>& EagerRows = EagerModel.GetEvents();
	TestFalse(TEXT("Lazy model clears pending flag after GetEvents()"), LazyModel.HasPendingEventRows());
	const int64 MaterializedBytes = LazyModel.GetAllocatedSize();
	TestTrue(TEXT("Lazy model used less memory before materialization"), LazyBytes < MaterializedBytes);

	if (TestEqual(TEXT("Lazy and eager row counts match"), LazyRows.Num(), EagerRows.Num()))
	{
		for (int32 Index = 0; Index < LazyRows.Num(); ++Index)
		{
			TestEqual(TEXT("Row time matches"), LazyRows[Index]->RecordingTime, EagerRows[Index]->RecordingTime);
			TestEqual(TEXT("Row kind matches"), static_cast<uint8>(LazyRows[Index]->Kind), static_cast<uint8>(EagerRows[Index]->Kind));
			TestEqual(TEXT("Row ObjectId matches"), LazyRows[Index]->ObjectId.GetMainId(), EagerRows[Index]->ObjectId.GetMainId());
			TestEqual(TEXT("Row message matches"), LazyRows[Index]->GetMessage(), EagerRows[Index]->GetMessage());
			TestEqual(TEXT("Row ProviderEventIndex matches"), LazyRows[Index]->ProviderEventIndex, EagerRows[Index]->ProviderEventIndex);
		}
	}

	return !HasAnyErrors();
}

#endif
