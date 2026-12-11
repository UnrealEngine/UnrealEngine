// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationRecordingControl.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Common/ProviderLock.h"
#include "CoreGlobals.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/App.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavigationPolygonRecordingLocalControl.h"
#include "NavigationRewindSettings.h"
#include "NavigationStateModel.h"
#include "NavigationTilesTrace.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationTileDebug.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMesh/RecastHelpers.h"
#include "AI/Navigation/NavigationTypes.h"
#include "Detour/DetourAlloc.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshBuilder.h"
#include "Detour/DetourStatus.h"
#include "RHIShaderPlatform.h"
#include "TraceServices/AnalyzerFactories.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "ObjectTrace.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "RelayTraceDataWriter.h"
#include "RemoteSessionsManager.h"
#include "Serialization/BufferArchive.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Analysis.h"
#include "Trace/Analyzer.h"
#include "Trace/DataStream.h"
#include "Trace/Detail/Channel.h"
#include "Trace/Trace.h"
#include "TraceBasedDebuggerRuntime.h"
#include <atomic>
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#if WITH_TRACE_BASED_DEBUGGERS
DEFINE_LOG_CATEGORY_STATIC(LogNavigationRuntimeTransitions, Log, All);

namespace UE::Navigation::Rewind::Tests
{
	static bool IsRuntimeTestChannelEnabled()
	{
		const UE::Trace::FChannel* const Channel = UE::Trace::FindChannel(TEXT("NavigationEvents"));
		return Channel && Channel->IsEnabled();
	}

	class FTraceRuntimeFixture final : public UE::TraceBasedDebuggers::FRuntimeModule
	{
	public:
		FTraceRuntimeFixture()
			: FRuntimeModule(LogNavigationRuntimeTransitions, FGuid::NewGuid())
		{
		}

		virtual ~FTraceRuntimeFixture() override
		{
			// The base destructor leaves the trace delegates and the clock ticker bound to this instance
			OnStopped = {};
			if (IsRecording())
			{
				StopRecording();
			}
		}

		// The start hook runs on the trace worker
		std::atomic<int32> Started{0};
		int32 Stopped = 0;
		TFunction<void()> OnStopped;
		TFunction<void()> OnChannelsEnabled;
		bool bEnableObject = false;

		virtual void OnEnableRequiredTraceChannelsInternal() override
		{
			UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true);
			if (bEnableObject)
			{
				UE::Trace::ToggleChannel(TEXT("Object"), true);
			}

			if (OnChannelsEnabled)
			{
				OnChannelsEnabled();
			}
		}

		virtual void OnRecordingStartedInternal() override
		{
			++Started;
		}

		virtual void OnRecordingStoppedInternal() override
		{
			++Stopped;
			UE::Trace::ToggleChannel(TEXT("NavigationEvents"), false);
			if (OnStopped)
			{
				OnStopped();
			}
		}
	};
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationTraceRuntimeTransitionsTest,
	"System.Navigation.Insights.Rewind.TraceRuntime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FNavigationTraceRuntimeTransitionsTest::GetTests(TArray<FString>& OutNames, TArray<FString>& OutCommands) const
{
	for (const TCHAR* Case : {TEXT("ReplacementBaseline"), TEXT("ReentrantStopStart"), TEXT("ExtensionChannelRestoration"),
		TEXT("ClockDuringTransition"), TEXT("FailedStartClock")})
	{
		OutNames.Add(Case);
		OutCommands.Add(Case);
	}
}

bool FNavigationTraceRuntimeTransitionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::Rewind::Tests;
	if (UE::Trace::IsTracing())
	{
		AddWarning(TEXT("Runtime transitions require exclusive ownership of a trace connection."));
		return true;
	}

	const bool bOriginalChannel = IsRuntimeTestChannelEnabled();
	UE::Trace::ToggleChannel(TEXT("NavigationEvents"), false);
	TestFalse(TEXT("The fixture establishes a disabled channel baseline"), IsRuntimeTestChannelEnabled());
	FTraceRuntimeFixture First;
	FTraceRuntimeFixture Second;
	const UE::Trace::FChannel* const ObjectChannel = UE::Trace::FindChannel(TEXT("Object"));
	const bool bOriginalObject = ObjectChannel && ObjectChannel->IsEnabled();
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/NavigationTraceRuntime");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString File = Directory / FGuid::NewGuid().ToString();
	const FString ReplacementFile = Directory / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT
	{
		First.OnStopped = {};
		if (First.IsRecording())
		{
			First.StopRecording();
		}

		if (Second.IsRecording())
		{
			Second.StopRecording();
		}

		const double Deadline = FPlatformTime::Seconds() + 5.;
		while (UE::Trace::IsTracing() && FPlatformTime::Seconds() < Deadline)
		{
			UE::Trace::Update();
			FPlatformProcess::SleepNoStats(0.01f);
		}
		TestFalse(TEXT("The fixture releases its trace connection before the next case"), UE::Trace::IsTracing());

		UE::Trace::ToggleChannel(TEXT("NavigationEvents"), bOriginalChannel);
		UE::Trace::ToggleChannel(TEXT("Object"), bOriginalObject);
		for (const FString& TraceFile : {File, ReplacementFile})
		{
			IFileManager::Get().Delete(*(TraceFile + TEXT(".utrace")));
		}
	};
	const auto Start = [](FTraceRuntimeFixture& Runtime, const FString& Target)
	{
		const TArray<FString> Arguments{TEXT("-tracefile=") + Target};
		Runtime.StartRecording(Arguments);
		const double Deadline = FPlatformTime::Seconds() + 5.;
		while (!UE::Trace::IsTracing() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::SleepNoStats(0.01f);
		}

		return Runtime.IsRecording() && UE::Trace::IsTracing();
	};
	const auto Pump = [](const FTraceRuntimeFixture& Runtime, int32 ExpectedStarts)
	{
		const double Deadline = FPlatformTime::Seconds() + 5.;
		do
		{
			FTSTicker::GetCoreTicker().Tick(0.f);
			FPlatformProcess::SleepNoStats(0.01f);
		} while (Runtime.Started < ExpectedStarts && FPlatformTime::Seconds() < Deadline);
	};
	// The trace worker adds the clock ticker after the start hook, so the first ticks can run before it exists
	const auto WaitForClock = [](const FTraceRuntimeFixture& Runtime)
	{
		const double Deadline = FPlatformTime::Seconds() + 5.;
		while (Runtime.GetAccumulatedRecordingTime() <= 0.f && FPlatformTime::Seconds() < Deadline)
		{
			FTSTicker::GetCoreTicker().Tick(0.01f);
			FPlatformProcess::SleepNoStats(0.01f);
		}
	};

	if (Parameters == TEXT("ExtensionChannelRestoration"))
	{
		First.bEnableObject = true;
		UE::Trace::ToggleChannel(TEXT("Object"), false);
		UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true);
	}

	if (Parameters == TEXT("FailedStartClock"))
	{
		const TSharedRef<UE::FUnattendedScriptScope> UnattendedDialogGuard = MakeShared<UE::FUnattendedScriptScope>();
		UE::TraceBasedDebuggers::FStartRecordingCommandMessage Command;
		Command.InstanceId = FApp::GetInstanceId();
		Command.RecordingMode = static_cast<UE::TraceBasedDebuggers::ERecordingMode>(MAX_uint8);
		Command.TransportMode = UE::TraceBasedDebuggers::ETraceTransportMode::FileSystem;
#if DO_ENSURE
		ResetEnsureState();
		int32 ExpectedEnsureCount = 0;
		TFunction<bool(const FEnsureHandlerArgs&)> PreviousEnsureHandler = GetEnsureHandler();
		SetEnsureHandler([&ExpectedEnsureCount, PreviousEnsureHandler](const FEnsureHandlerArgs& Args)
		{
			if (FCStringAnsi::Strcmp(Args.Expression, "bIsRecording") == 0
				&& FCString::Strstr(Args.Message, TEXT("The start recording command was called with invalid arguments")))
			{
				++ExpectedEnsureCount;
				return true;
			}

			return PreviousEnsureHandler ? PreviousEnsureHandler(Args) : false;
		});
		ON_SCOPE_EXIT
		{
			SetEnsureHandler(MoveTemp(PreviousEnsureHandler));
		};
#endif
		AddExpectedError(TEXT("ReportRecordingStartFailure"), EAutomationExpectedErrorFlags::Contains, 1, false);
		First.StartRecording(Command);
		// The queued failure dialog must run before the unattended guard is released.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([UnattendedDialogGuard](float)
		{
			return false;
		}));
#if DO_ENSURE
		TestEqual(TEXT("Invalid startup triggers exactly its expected ensure"), ExpectedEnsureCount, 1);
#endif
		TestFalse(TEXT("Failed startup rolls back recording ownership"), First.IsRecording());
		TestFalse(TEXT("A retained clock rejects failed startup"), First.GetRecordingTimeSource()->ReadTime().IsSet());
		TestEqual(TEXT("Failed startup exposes no accumulated recording time"), First.GetAccumulatedRecordingTime(), 0.f);
		return !HasAnyErrors();
	}

	if (!TestTrue(TEXT("The fixture owns an active trace before pumping the connection callback"), Start(First, File)))
	{
		return false;
	}

	if (Parameters == TEXT("ClockDuringTransition"))
	{
		Pump(First, 1);
		WaitForClock(First);
		const float Before = First.GetAccumulatedRecordingTime();
		FTSTicker::GetCoreTicker().Tick(0.25f);
		TestEqual(TEXT("The timer advances exactly once per tick"), First.GetAccumulatedRecordingTime(), Before + 0.25f);
		const TSharedRef<const UE::TraceBasedDebuggers::FRecordingTimeSource, ESPMode::ThreadSafe> Clock =
			First.GetRecordingTimeSource();
		First.StopRecording();
		FTSTicker::GetCoreTicker().Tick(0.25f);
		TestFalse(TEXT("A stopped timer cannot revive the retained clock"), Clock->ReadTime().IsSet());
	}
	else if (Parameters == TEXT("ExtensionChannelRestoration"))
	{
		Pump(First, 1);
		TestNotNull(TEXT("The Object channel exists"), ObjectChannel);
		if (!ObjectChannel)
		{
			return false;
		}

		TestTrue(TEXT("The runtime enables Object before extension startup"), ObjectChannel->IsEnabled());
		First.OnStopped = []()
		{
			UE::Trace::ToggleChannel(TEXT("Object"), true);
			UE::Trace::ToggleChannel(TEXT("NavigationEvents"), false);
		};
		WaitForClock(First);
		FTSTicker::GetCoreTicker().Tick(0.25f);
		const TSharedRef<const UE::TraceBasedDebuggers::FRecordingTimeSource, ESPMode::ThreadSafe> Clock =
			First.GetRecordingTimeSource();
		TestTrue(TEXT("The authoritative recording elapsed clock advances"), First.GetAccumulatedRecordingTime() > 0.f);
		TestEqual(TEXT("A retained callback clock reads authoritative elapsed time"),
			Clock->ReadTime().Get(-1.f), First.GetAccumulatedRecordingTime());
		const double StopStartedAt = FPlatformTime::Seconds();
		First.StopRecording();
		AddInfo(FString::Printf(TEXT("TraceRuntimeStopLatency seconds=%.6f tracing=%d"),
			FPlatformTime::Seconds() - StopStartedAt, UE::Trace::IsTracing()));
		TestFalse(TEXT("Final restoration overrides the extension's enabled Object snapshot"), ObjectChannel->IsEnabled());
		TestTrue(TEXT("Final restoration preserves NavigationEvents enabled before recording"), IsRuntimeTestChannelEnabled());
		TestEqual(TEXT("Stopping resets the authoritative elapsed clock"), First.GetAccumulatedRecordingTime(), 0.f);
		TestFalse(TEXT("A retained callback clock rejects stopped recordings"), Clock->ReadTime().IsSet());
	}
	else if (Parameters == TEXT("ReplacementBaseline"))
	{
		Pump(First, 1);
		TestTrue(TEXT("The first recording enables its required channel"), IsRuntimeTestChannelEnabled());
		First.OnStopped = [this]()
		{
			TestFalse(TEXT("The old stop hook disables its required channel"), IsRuntimeTestChannelEnabled());
		};
		// The replacement stops the first recording's trace, which that recording did not request
		AddExpectedMessagePlain(TEXT("Trace Recording has been stopped unexpectedly"), ELogVerbosity::Warning);
		if (!TestTrue(TEXT("The replacement obtains the trace"), Start(Second, ReplacementFile)))
		{
			return false;
		}

		TestFalse(TEXT("Replacement drains the old recording synchronously"), First.IsRecording());
		TestEqual(TEXT("Replacement balances the old start hook"), First.Stopped, 1);
		Pump(Second, 1);
		TestTrue(TEXT("The replacement enables its required channel after accepting the trace"),
			IsRuntimeTestChannelEnabled());
		Second.StopRecording();
		TestFalse(TEXT("Replacement restores the baseline from before either recording"),
			IsRuntimeTestChannelEnabled());
	}
	else if (Parameters == TEXT("ReentrantStopStart"))
	{
		Pump(First, 1);
		First.OnStopped = [&First, &ReplacementFile, &Start, &Pump]()
		{
			Start(First, ReplacementFile);
			Pump(First, 2);
		};
		First.StopRecording();
		TestTrue(TEXT("A stop listener can establish its next recording"), First.IsRecording());
		TestEqual(TEXT("Both recording generations receive their own start hooks"), First.Started, 2);
		TestTrue(TEXT("The old stop does not overwrite the new generation's channels"),
			IsRuntimeTestChannelEnabled());
	}

	return !HasAnyErrors();
}

#if WITH_RECAST && OBJECT_TRACE_ENABLED
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationSavedRecordingTest,
	"System.Navigation.Insights.Rewind.TraceRuntime.SavedRecordingRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationSavedRecordingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	using namespace UE::Navigation::Rewind::Tests;
	if (UE::Trace::IsTracing())
	{
		AddError(TEXT("Saved-recording coverage requires exclusive ownership of a trace connection."));
		return false;
	}

	const UWorld::InitializationValues Values = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
	UWorld* const World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
	if (!TestNotNull(TEXT("The saved-recording fixture has an isolated world"), World))
	{
		return false;
	}
	UNavigationSystemV1* const Navigation = NewObject<UNavigationSystemV1>(World);
	World->SetNavigationSystem(Navigation);
	ARecastNavMesh* const NavMesh = World->SpawnActor<ARecastNavMesh>();
	ON_SCOPE_EXIT
	{
		if (NavMesh)
		{
			Navigation->UnregisterNavData(NavMesh);
			NavMesh->CleanUp();
		}
		World->DestroyWorld(false);
	};
	if (!TestNotNull(TEXT("The saved-recording fixture has a navmesh"), NavMesh))
	{
		return false;
	}
	Navigation->NavDataSet.AddUnique(NavMesh);
	NavMesh->bFixedTilePoolSize = true;
	NavMesh->TilePoolSize = 16;
	NavMesh->TileNumberHardLimit = 16;
	NavMesh->bEnableProgressiveBuild = false;
	NavMesh->NavMeshOriginOffset = FVector::ZeroVector;
	class AUTORTFM_ENABLE FSavedRecordingGenerator : public FRecastNavMeshGenerator
	{
	public:
		explicit FSavedRecordingGenerator(ARecastNavMesh& InNavMesh) : FRecastNavMeshGenerator(InNavMesh)
		{
		}
		using FRecastNavMeshGenerator::ConstructTiledNavMesh;
		using FRecastNavMeshGenerator::Init;
	};
	FSavedRecordingGenerator Generator(*NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The fixture constructs a real Detour mesh"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}
	dtNavMesh* const Mesh = NavMesh->GetRecastMesh();
	const unsigned short Vertices[] = {0, 0, 0, 100, 0, 0, 100, 0, 100, 0, 0, 100};
	const unsigned short Polygons[] = {0, 1, 2, 3, 0xffff, 0xffff, 0xffff, 0xffff};
	const unsigned short Flags[] = {1};
	const unsigned char Areas[] = {RECAST_DEFAULT_AREA};
	dtNavMeshCreateParams Tile = {};
	Tile.verts = Vertices;
	Tile.vertCount = 4;
	Tile.polys = Polygons;
	Tile.polyFlags = Flags;
	Tile.polyAreas = Areas;
	Tile.polyCount = 1;
	Tile.nvp = 4;
	Tile.cs = Mesh->m_params.tileWidth / 100.;
	Tile.ch = 1.;
	Tile.walkableHeight = 2.;
	Tile.walkableRadius = 1.;
	Tile.walkableClimb = 1.;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Tile.bmin[Axis] = Mesh->m_params.orig[Axis];
		Tile.bmax[Axis] = Tile.bmin[Axis] + Mesh->m_params.tileWidth;
	}
	unsigned char* Data = nullptr;
	int DataSize = 0;
	if (!TestTrue(TEXT("The fixture builds tile data"), dtCreateNavMeshData(&Tile, &Data, &DataSize)))
	{
		return false;
	}
	const dtStatus Added = Mesh->addTile(Data, DataSize, DT_TILE_FREE_DATA, 0, nullptr);
	if (!TestTrue(TEXT("The real navmesh owns the fixture tile"), dtStatusSucceed(Added)))
	{
		dtFree(Data, DT_ALLOC_PERM_TILE_DATA);
		return false;
	}
	const FVector Start = Recast2UnrealPoint(FVector(Tile.bmin[0] + 10. * Tile.cs, Tile.bmin[1], Tile.bmin[2] + 10. * Tile.cs));
	const FVector End = Recast2UnrealPoint(FVector(Tile.bmin[0] + 70. * Tile.cs, Tile.bmin[1], Tile.bmin[2] + 10. * Tile.cs));
	World->ViewLocationsRenderedLastFrame = {Start};

	const TCHAR* Channels[] = {TEXT("NavigationEvents"), TEXT("NavigationTiles"), TEXT("NavigationPathfinding"), TEXT("Object")};
	bool OriginalChannels[UE_ARRAY_COUNT(Channels)];
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Channels); ++Index)
	{
		const UE::Trace::FChannel* const Channel = UE::Trace::FindChannel(Channels[Index]);
		OriginalChannels[Index] = Channel && Channel->IsEnabled();
	}
	FTraceRuntimeFixture Runtime;
	Runtime.bEnableObject = true;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/NavigationTraceRuntime");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString File = Directory / (TEXT("SavedRecording-") + FGuid::NewGuid().ToString() + TEXT(".utrace"));
	const FString LiveFile = File + TEXT(".live.utrace");
	ON_SCOPE_EXIT
	{
		if (Runtime.IsRecording())
		{
			Runtime.StopRecording();
		}
		const double Deadline = FPlatformTime::Seconds() + 5.;
		while (UE::Trace::IsTracing() && FPlatformTime::Seconds() < Deadline)
		{
			UE::Trace::Update();
			FPlatformProcess::SleepNoStats(0.01f);
		}
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Channels); ++Index)
		{
			UE::Trace::ToggleChannel(Channels[Index], OriginalChannels[Index]);
		}
		PollNavigationPathfindingRecording();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		TestFalse(TEXT("The saved-recording fixture releases its writer"), UE::Trace::IsTracing());
		IFileManager::Get().Delete(*LiveFile);
		IFileManager::Get().Delete(*File);
	};
	Runtime.StartRecording(TArray<FString>{TEXT("-tracefile=") + File});
	const double Deadline = FPlatformTime::Seconds() + 5.;
	while (Runtime.Started != 1 && FPlatformTime::Seconds() < Deadline)
	{
		UE::Trace::Update();
		FTSTicker::GetCoreTicker().Tick(0.f);
		FPlatformProcess::SleepNoStats(0.01f);
	}
	if (!TestEqual(TEXT("The real file writer connects"), Runtime.Started, 1))
	{
		return false;
	}
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	ToggleNavigationPathfindingChannel(true);
	PollNavigationPathfindingRecording();
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	TestTrue(TEXT("The production collection gate processes channel activation"), IsNavMeshDirtyStatsEnabled());
	const UE::Trace::FChannel* const EventChannel = UE::Trace::FindChannel(TEXT("NavigationEvents"));
	TestTrue(TEXT("The production event channel is enabled"), EventChannel && EventChannel->IsEnabled());
	TArray<uint64> LiveQueryIds;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FPathFindingQuery Query(NavMesh, *NavMesh, Start, End);
		Query.SetNavAgentProperties(NavMesh->GetConfig());
		Query.SetDefaultQueryFilterIfUnset();
		const FPathFindingResult Result = Navigation->FindPathSync(Query);
		TestTrue(TEXT("The recording contains a real successful pathfind"), Result.IsSuccessful());
		FPathfindingRecord Record;
		if (TestTrue(TEXT("The live recorder retained the engine query"), GetPathfindingLastRecord(Record)))
		{
			LiveQueryIds.Add(Record.Id);
		}
	}
	// The editor's saved window can be wider than one Collect call visits, so pin the defaults for this test.
	int32 PreviousWindowTiles = 0;
	int32 PreviousBytesPerSecond = 0;
	GetNavigationTileRecordingLimits(PreviousWindowTiles, PreviousBytesPerSecond);
	SetNavigationTileRecordingLimits(5, 64 * 1024);
	ON_SCOPE_EXIT
	{
		if (PreviousWindowTiles > 0 || PreviousBytesPerSecond > 0)
		{
			SetNavigationTileRecordingLimits(PreviousWindowTiles, PreviousBytesPerSecond);
		}
		else
		{
			ClearNavigationTileRecordingLimits();
		}
	};
	FNavigationTileDebugRecorder TileRecorder;
	int32 LiveTileSnapshots = 0;
	constexpr int32 MaxCollectCalls = 32;
	for (int32 Call = 0; Call < MaxCollectCalls && LiveTileSnapshots == 0; ++Call)
	{
		TArray<FNavigationTileDebugRecord> TileRecords;
		TileRecorder.Collect(*NavMesh, {}, 1. + Call, TileRecords);
		for (const FNavigationTileDebugRecord& Record : TileRecords)
		{
			LiveTileSnapshots += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
			WriteNavigationTileDebugRecord(*NavMesh, Record);
		}
	}
	TestTrue(TEXT("The real tile collector emitted polygon snapshots"), LiveTileSnapshots > 0);
	TestTrue(TEXT("The session queues a navigation dirty event"), QueueNavMeshDirtyDebugText(*NavMesh,
		TEXT("Dirty: sequence=1 source=SavedRecording flags=1 tile_marks=1 marked_tiles=\"0:0\" min_x=-100 min_y=-100 min_z=-1 max_x=0 max_y=0 max_z=1")));
	FNavigationRecordingTestAccess::Flush(FPlatformTime::Seconds());
	UE::Trace::Update();
	if (!TestTrue(TEXT("The live session can be inspected before closing"), FTraceAuxiliary::WriteSnapshot(*LiveFile)))
	{
		return false;
	}
	const auto Analyze = [this](const FString& TraceFile, FNavigationTilesProvider& Provider)
	{
		UE::Trace::FFileDataStream Stream;
		if (!TestTrue(TEXT("The saved file opens for the real navigation analyzer"), Stream.Open(*TraceFile)))
		{
			return false;
		}
		FNavigationTilesAnalyzer Analyzer(Provider);
		UE::Trace::FAnalysisContext Context;
		Context.AddAnalyzer(Analyzer);
		Context.Process(Stream).Wait();
		return true;
	};
	FNavigationTilesProvider LiveProvider;
	if (!Analyze(LiveFile, LiveProvider))
	{
		return false;
	}
	Runtime.StopRecording();
	UE::Trace::Update();
	FNavigationTilesProvider SavedProvider;
	if (!Analyze(File, SavedProvider))
	{
		return false;
	}
	// The live snapshot also carries earlier events from the in-memory trace history; count only this navmesh's events.
	const uint64 FixtureNavDataId = FObjectTrace::GetObjectId(NavMesh);
	struct FRecordingEventCounts
	{
		uint64 TileSnapshots = 0;
		int32 NavigationEvents = 0;
	};
	const auto CountEvents = [FixtureNavDataId](const FNavigationTilesProvider& Provider)
	{
		uint64 Cursor = 0;
		FRecordingEventCounts Counts;
		Provider.ReadEvents(Cursor, [&Counts, FixtureNavDataId](const FNavigationStateEventRef& EventRef)
		{
			const FNavigationStateEvent& Event = *EventRef;
			if (Event.NavDataId != FixtureNavDataId)
			{
				return;
			}

			Counts.TileSnapshots += Event.GetPolygonsPtr() != nullptr;
			Counts.NavigationEvents += Event.Kind != ENavigationRecordKind::Pathfind && Event.Kind != ENavigationRecordKind::Polygons
				&& Event.Kind != ENavigationRecordKind::ViewerWindow && Event.Kind != ENavigationRecordKind::ViewerMetadata
				&& Event.Kind != ENavigationRecordKind::PathInvalidated && Event.Kind != ENavigationRecordKind::PathAsync;
		});
		return Counts;
	};
	uint64 LiveRejectedPayloads = 0;
	uint64 LiveTotalTileSnapshots = 0;
	FRecordingEventCounts LiveCounts;
	{
		TraceServices::FProviderReadScopeLock LiveRead(LiveProvider);
		LiveRejectedPayloads = LiveProvider.GetRejectedPayloads();
		LiveTotalTileSnapshots = LiveProvider.GetTilesReceived();
		LiveCounts = CountEvents(LiveProvider);
	}
	TraceServices::FProviderReadScopeLock SavedRead(SavedProvider);
	const FRecordingEventCounts SavedCounts = CountEvents(SavedProvider);
	TestEqual(TEXT("Live decoding accepts every current payload"), LiveRejectedPayloads, uint64(0));
	TestEqual(TEXT("Saved decoding accepts every current payload"), SavedProvider.GetRejectedPayloads(), uint64(0));
	TestEqual(TEXT("Saved tile snapshots match the live collector"), SavedProvider.GetTilesReceived(), uint64(LiveTileSnapshots));
	TestEqual(TEXT("Saved tile snapshots match the live provider for this navmesh"), SavedCounts.TileSnapshots, LiveCounts.TileSnapshots);
	TArray<uint64> SavedQueryIds;
	uint64 SavedCursor = 0;
	SavedProvider.ReadEvents(SavedCursor, [&SavedQueryIds](const FNavigationStateEventRef& EventRef)
	{
		const FNavigationStateEvent& Event = *EventRef;
		if (const UE::Navigation::FPathfindingRecord* const Query = Event.GetPathfindingPtr())
		{
			SavedQueryIds.Add(Query->Id);
		}
	});
	LiveQueryIds.Sort();
	SavedQueryIds.Sort();
	TestEqual(TEXT("Saved pathfind count matches the three live solves"), SavedQueryIds.Num(), 3);
	TestTrue(TEXT("Saved pathfind IDs match the live recorder"), SavedQueryIds == LiveQueryIds);
	TestTrue(TEXT("The live provider received navigation events"), LiveCounts.NavigationEvents > 0);
	TestEqual(TEXT("Saved navigation event count matches the live provider"), SavedCounts.NavigationEvents, LiveCounts.NavigationEvents);
	AddInfo(FString::Printf(TEXT("SavedRecordingRoundTrip pathfinds=%d tiles=%llu live_tiles=%llu live_total_tiles=%llu navigation_events=%d rejected=%llu"),
		SavedQueryIds.Num(), SavedCounts.TileSnapshots, LiveCounts.TileSnapshots, LiveTotalTileSnapshots,
		SavedCounts.NavigationEvents, SavedProvider.GetRejectedPayloads()));
	return !HasAnyErrors();
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTraceFirstFrameMetadataTest,
	"System.Navigation.Insights.Rewind.TraceRuntime.FirstFrameObjectMetadata",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationTraceFirstFrameMetadataTest::RunTest(const FString& Parameters)
{
#if OBJECT_TRACE_ENABLED && FRAME_TRACE_ENABLED
	using namespace UE::Navigation::Rewind::Tests;
	if (UE::Trace::IsTracing())
	{
		AddInfo(TEXT("An active trace owns the channels; first-frame metadata measurement is skipped."));

		return true;
	}

	const UWorld::InitializationValues Initialization = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Initialization);
	if (!TestNotNull(TEXT("The recording fixture has an isolated world"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	AActor* const EarlyActor = World->SpawnActor<AActor>();
	APawn* const LateActor = World->SpawnActor<APawn>();
	if (!TestNotNull(TEXT("The early actor exists"), EarlyActor)
		|| !TestNotNull(TEXT("The connected control actor exists"), LateActor))
	{
		return false;
	}

	FObjectTrace::Reset();
	const uint64 EarlyId = FObjectTrace::GetObjectId(EarlyActor);
	const uint64 LateId = FObjectTrace::GetObjectId(LateActor);
	const FString EarlyName = EarlyActor->GetName();
	const FString LateName = LateActor->GetName();
	FTraceRuntimeFixture Runtime;
	Runtime.bEnableObject = true;
	bool bEarlyAttempted = false;
	bool bEarlyEmitted = false;
	bool bEarlyTracing = false;
	bool bEarlyConnected = false;
	uint64 FixtureFrameStartCycle = 0;
	const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Connected =
		MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	const FDelegateHandle ConnectionHandle = FTraceAuxiliary::OnConnection.AddLambda(
		[Connected]()
		{
			Connected->store(true, std::memory_order_release);
		});
	ON_SCOPE_EXIT
	{
		FTraceAuxiliary::OnConnection.Remove(ConnectionHandle);
	};
	Runtime.OnChannelsEnabled =
		[EarlyActor, Connected, &bEarlyAttempted, &bEarlyEmitted, &bEarlyTracing, &bEarlyConnected]()
	{
		if (!bEarlyAttempted)
		{
			bEarlyAttempted = true;
			bEarlyTracing = UE::Trace::IsTracing();
			bEarlyConnected = Connected->load(std::memory_order_acquire);
			bEarlyEmitted = FObjectTrace::OutputObject(EarlyActor);
		}
	};
	ON_SCOPE_EXIT
	{
		Runtime.OnChannelsEnabled = nullptr;
		if (Runtime.IsRecording())
		{
			Runtime.StopRecording();
		}
	};
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/NavigationTraceRuntime");
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString File = Directory / (TEXT("FirstFrameMetadata-") + FGuid::NewGuid().ToString()
		+ TEXT(".utrace"));
	Runtime.StartRecording(TArray<FString>{TEXT("-tracefile=") + File});
	const double Deadline = FPlatformTime::Seconds() + 5.;
	while (Runtime.Started != 1 && FPlatformTime::Seconds() < Deadline)
	{
		UE::Trace::Update();
		FTSTicker::GetCoreTicker().Tick(0.f);
		FPlatformProcess::SleepNoStats(0.01f);
	}

	if (!TestEqual(TEXT("The real writer reaches its connected start hook"), Runtime.Started, 1))
	{
		return false;
	}

	// The start hook runs on the trace worker, so the first frame is traced here on the game thread
	FixtureFrameStartCycle = FPlatformTime::Cycles64();
	FMiscTrace::OutputBeginFrame(TraceFrameType_Game);
	FObjectTrace::OutputObject(EarlyActor);
	FObjectTrace::OutputObject(LateActor);
	FObjectTrace::OutputObjectTransform(EarlyActor, FTransform::Identity, ETeleportType::None);
	FObjectTrace::OutputObjectTransform(LateActor, FTransform::Identity, ETeleportType::None);
	FMiscTrace::OutputEndFrame(TraceFrameType_Game);

	Runtime.StopRecording();
	TestTrue(TEXT("Required-channel enabling attempts early actor metadata"), bEarlyAttempted);
	TestTrue(TEXT("The emitter accepts the early actor metadata"), bEarlyEmitted);

	class AUTORTFM_ENABLE FMetadataAnalyzer final : public UE::Trace::IAnalyzer
	{
	public:
		struct FRecordedObject
		{
			FString Name;
			uint64 ClassId = 0;
		};
		TMap<uint64, FRecordedObject> Objects;
		TMap<uint64, FString> Types;
		TMap<uint64, uint64> TransformCycles;
		TArray<uint64> FrameStarts;
		TArray<uint64> FrameEnds;

		virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
		{
			Context.InterfaceBuilder.RouteEvent(0, "Object", "Object");
			Context.InterfaceBuilder.RouteEvent(1, "Object", "Class");
			Context.InterfaceBuilder.RouteEvent(1, "Object", "Type");
			Context.InterfaceBuilder.RouteEvent(2, "Object", "ObjectTransform");
			Context.InterfaceBuilder.RouteEvent(3, "Misc", "BeginFrame");
			Context.InterfaceBuilder.RouteEvent(4, "Misc", "EndFrame");
		}

		virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
		{
			const FEventData& Data = Context.EventData;
			if (RouteId == 0)
			{
				FRecordedObject Object;
				Data.GetString("Name", Object.Name);
				Object.ClassId = Data.GetValue<uint64>("ClassId");
				Objects.Add(Data.GetValue<uint64>("Id"), MoveTemp(Object));
			}
			else if (RouteId == 1)
			{
				FString Name;
				Data.GetString("Name", Name);
				Types.Add(Data.GetValue<uint64>("Id"), MoveTemp(Name));
			}
			else if (RouteId == 2)
			{
				TransformCycles.Add(Data.GetValue<uint64>("Id"), Data.GetValue<uint64>("Cycle"));
			}
			else if (Data.GetValue<uint8>("FrameType") == TraceFrameType_Game)
			{
				(RouteId == 3 ? FrameStarts : FrameEnds).Add(Data.GetValue<uint64>("Cycle"));
			}

			return true;
		}
	};
	FMetadataAnalyzer Analyzer;
	UE::Trace::FFileDataStream Stream;
	if (!TestTrue(TEXT("The actual trace file opens for analysis"), Stream.Open(*File)))
	{
		return false;
	}

	UE::Trace::FAnalysisContext Analysis;
	Analysis.AddAnalyzer(Analyzer);
	UE::Trace::FAnalysisProcessor Processor = Analysis.Process(Stream);
	Processor.Wait();
	const int32 FixtureFrameIndex = Analyzer.FrameStarts.IndexOfByPredicate(
		[FixtureFrameStartCycle](uint64 Cycle)
		{
			return Cycle >= FixtureFrameStartCycle;
		});
	if (!TestTrue(TEXT("The first fixture frame has a recorded begin event"),
		Analyzer.FrameStarts.IsValidIndex(FixtureFrameIndex)))
	{
		return false;
	}

	const uint64 FrameStart = Analyzer.FrameStarts[FixtureFrameIndex];
	const int32 FrameEndIndex = Analyzer.FrameEnds.IndexOfByPredicate(
		[FrameStart](uint64 Cycle)
		{
			return Cycle >= FrameStart;
		});
	if (!TestTrue(TEXT("The first fixture frame has a recorded end event"),
		Analyzer.FrameEnds.IsValidIndex(FrameEndIndex)))
	{
		return false;
	}

	const uint64 FrameEnd = Analyzer.FrameEnds[FrameEndIndex];
	for (const uint64 ObjectId : {EarlyId, LateId})
	{
		const FMetadataAnalyzer::FRecordedObject* const Object = Analyzer.Objects.Find(ObjectId);
		const uint64* const Cycle = Analyzer.TransformCycles.Find(ObjectId);
		if (!TestNotNull(TEXT("The first frame's actor reference has recorded metadata"), Object)
			|| !TestNotNull(TEXT("The first frame contains the actor transform"), Cycle))
		{
			continue;
		}

		TestEqual(TEXT("The recorded actor name matches the live actor"), Object->Name,
			ObjectId == EarlyId ? EarlyName : LateName);
		const FString* const Type = Analyzer.Types.Find(Object->ClassId);
		if (TestNotNull(TEXT("The recorded actor type resolves"), Type))
		{
			TestEqual(TEXT("The recorded actor type matches the live actor"), *Type,
				ObjectId == EarlyId ? FString(TEXT("Actor")) : FString(TEXT("Pawn")));
		}

		TestTrue(TEXT("The actor reference belongs to the first fixture frame"),
			*Cycle >= FrameStart && *Cycle <= FrameEnd);
	}

	AddInfo(FString::Printf(TEXT("FirstFrameMetadata early_emitted=%d early_tracing=%d early_connected=%d objects=%d types=%d frames=%d fixture_frame=%d trace=%s"),
		bEarlyEmitted, bEarlyTracing, bEarlyConnected, Analyzer.Objects.Num(), Analyzer.Types.Num(),
		Analyzer.FrameStarts.Num(), FixtureFrameIndex, *File));
#endif

	return !HasAnyErrors();
}
#endif

namespace UE::Navigation::Rewind::Tests
{
	struct FControlFixture
	{
		double Now = 0.;
		TArray<FNavigationPolygonRecordingRequestMessage> Sent;
		FGuid Instance = FGuid::NewGuid();
		FGuid Session = FGuid::NewGuid();
		FGuid Runtime = FGuid::NewGuid();
		uint64 Revision = 0;
		FNavigationPolygonControlClient Client;

		FControlFixture()
			: Client([this]()
				{
					return Now;
				},
				[this](const FNavigationPolygonRecordingRequestMessage& Request)
				{
					Sent.Add(Request);
				})
		{
			Client.TransportChanged(true);
			Client.Select(Instance);
		}

		FNavigationPolygonRecordingStatusMessage Reply(
			bool bEnabled = false, bool bStarted = false, bool bDesired = false)
		{
			FNavigationPolygonRecordingStatusMessage Message;
			Message.RequestId = Sent.Last().RequestId;
			Message.InstanceId = Instance;
			Message.SessionId = Session;
			Message.RuntimeId = Runtime;
			Message.StateRevision = ++Revision;
			Message.Result = ENavigationPolygonRecordingResult::Accepted;
			Message.Reason = bDesired && !bStarted ?
				ENavigationPolygonRecordingReason::AwaitingRecording :
				ENavigationPolygonRecordingReason::None;
			Message.bChannelAvailable = true;
			Message.bChannelEnabled = bEnabled;
			Message.bRecordingStarted = bStarted;
			Message.bDesiredEnabled = bDesired;

			return Message;
		}

		void Receive(const FNavigationPolygonRecordingStatusMessage& Message)
		{
			Client.Receive(Message, Client.GetGeneration());
		}

		void Bootstrap()
		{
			Receive(Reply());
		}

		void Advance(double Time)
		{
			Now = Time;
			Client.Tick();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonBootstrapTest,
	"System.Navigation.Insights.Editor.RecordingControl.BootstrapIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonBootstrapTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	if (!TestEqual(TEXT("Selection sends one status request"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestFalse(TEXT("Bootstrap is explicitly read-only"), Fixture.Sent[0].bSetEnabled);
	TestFalse(TEXT("Bootstrap omits session identity"), Fixture.Sent[0].SessionId.IsValid());
	TestEqual(TEXT("Bootstrap targets concrete instance"), Fixture.Sent[0].InstanceId, Fixture.Instance);
	Fixture.Client.SetDesired(true);
	TestEqual(TEXT("Desired change waits for bootstrap"), Fixture.Sent.Num(), 1);
	Fixture.Bootstrap();
	if (!TestEqual(TEXT("Bootstrap permits one mutation"), Fixture.Sent.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("Second request mutates"), Fixture.Sent[1].bSetEnabled);
	TestEqual(TEXT("Mutation uses returned session"), Fixture.Sent[1].SessionId, Fixture.Session);
	TestFalse(TEXT("Enqueue does not confirm on"), Fixture.Client.GetStatus().bConfirmed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorPolygonReadbackTest,
	"System.Navigation.Insights.Editor.RecordingControl.MatchedReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonEpochRetryTest,
	"System.Navigation.Insights.Editor.RecordingControl.ReplayEpochRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonEpochRetryTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	const FNavigationPolygonRecordingRequestMessage OldMutation = Fixture.Sent.Last();
	FNavigationPolygonRecordingStatusMessage Rotation = Fixture.Reply();
	Rotation.Result = ENavigationPolygonRecordingResult::Rejected;
	Rotation.Reason = ENavigationPolygonRecordingReason::ControlCapacity;
	Rotation.ControlEpoch = 1;
	Fixture.Receive(Rotation);
	TestEqual(TEXT("A new replay epoch automatically retries the desired mutation"), Fixture.Sent.Num(), 3);
	TestEqual(TEXT("The retry adopts the authoritative epoch"), Fixture.Sent.Last().ControlEpoch, uint64(1));
	TestTrue(TEXT("An epoch refresh preserves the desired enable request"), Fixture.Sent.Last().bEnabled);
	TestTrue(TEXT("The retry has a fresh monotonic mutation sequence"),
		Fixture.Sent.Last().MutationSequence > OldMutation.MutationSequence);
	Rotation.RequestId = OldMutation.RequestId;
	Fixture.Receive(Rotation);
	TestEqual(TEXT("A delayed rejection cannot create another retry"), Fixture.Sent.Num(), 3);
	FNavigationPolygonRecordingStatusMessage Accepted = Fixture.Reply(true, true, true);
	Accepted.ControlEpoch = 1;
	Fixture.Receive(Accepted);
	TestTrue(TEXT("The new-epoch readback confirms the desired recording"), Fixture.Client.GetStatus().bEnabled);
	return !HasAnyErrors();
}

bool FNavigationEditorPolygonReadbackTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	TestTrue(TEXT("Pathfind confirms actual off"), Fixture.Client.GetStatus().bConfirmed);
	TestEqual(TEXT("Readback off"), Fixture.Client.GetStatus().State, ENavigationPolygonControlState::Off);
	Fixture.Client.SetDesired(true);
	Fixture.Receive(Fixture.Reply(true, true, true));
	TestTrue(TEXT("On requires actual channel and recording"), Fixture.Client.GetStatus().bEnabled);
	TestEqual(TEXT("Readback on"), Fixture.Client.GetStatus().State, ENavigationPolygonControlState::On);
	Fixture.Client.SetDesired(false);
	Fixture.Receive(Fixture.Reply(false, true, false));
	TestEqual(TEXT("Disable confirms off"), Fixture.Client.GetStatus().State, ENavigationPolygonControlState::Off);
	TestFalse(TEXT("Actual off"), Fixture.Client.GetStatus().bEnabled);
	FNavigationPolygonRecordingStatusMessage External = Fixture.Reply(true, true, true);
	External.RequestId = FGuid::NewGuid();
	Fixture.Receive(External);
	TestEqual(TEXT("A newer same-session external readback confirms actual on"),
		Fixture.Client.GetStatus().State, ENavigationPolygonControlState::On);
	External = Fixture.Reply(false, true, false);
	External.RequestId = FGuid::NewGuid();
	External.InstanceId = FGuid::NewGuid();
	Fixture.Receive(External);
	TestTrue(TEXT("A different instance cannot change acknowledged state"), Fixture.Client.GetStatus().bEnabled);
	External.InstanceId = Fixture.Instance;
	External.SessionId = FGuid::NewGuid();
	Fixture.Receive(External);
	TestTrue(TEXT("A different session cannot change acknowledged state"), Fixture.Client.GetStatus().bEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonDefaultArmedTest,
	"System.Navigation.Insights.Editor.RecordingControl.DefaultArmed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonDefaultArmedTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	FNavigationPolygonRecordingStatusMessage Message = Fixture.Reply();
	Message.bRecordPolygonsByDefault = true;
	Fixture.Receive(Message);
	TestEqual(TEXT("An idle runtime that records polygons by default is armed"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Armed);
	TestTrue(TEXT("The checkbox shows the default as checked"), Fixture.Client.GetStatus().bDesiredEnabled);

	Fixture.Client.Query();
	Message = Fixture.Reply(true, true);
	Message.bRecordPolygonsByDefault = true;
	Fixture.Receive(Message);
	TestEqual(TEXT("A started recording with the default channel on is on"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::On);

	FControlFixture Off;
	Off.Bootstrap();
	TestEqual(TEXT("An idle runtime with the default off is off"), Off.Client.GetStatus().State,
		ENavigationPolygonControlState::Off);
	TestFalse(TEXT("The checkbox shows the default as unchecked"), Off.Client.GetStatus().bDesiredEnabled);

	FControlFixture Preference;
	Preference.Bootstrap();
	Preference.Client.SetDesired(false);
	Message = Preference.Reply();
	Message.bRecordPolygonsByDefault = true;
	Preference.Receive(Message);
	TestEqual(TEXT("A stored off preference overrides the default"), Preference.Client.GetStatus().State,
		ENavigationPolygonControlState::Off);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonFailureTest,
	"System.Navigation.Insights.Editor.RecordingControl.ArmedUnavailableFailures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonFailureTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	Fixture.Receive(Fixture.Reply(false, false, true));
	TestEqual(TEXT("Accepted idle preference is armed"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Armed);
	TestFalse(TEXT("Armed is not enabled"), Fixture.Client.GetStatus().bEnabled);
	Fixture.Client.Query();
	FNavigationPolygonRecordingStatusMessage Message = Fixture.Reply();
	Message.bChannelAvailable = false;
	Fixture.Receive(Message);
	TestEqual(TEXT("Absent readback is unknown"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Unknown);
	TestFalse(TEXT("Unavailable channel cannot confirm off"), Fixture.Client.GetStatus().bConfirmed);
	Fixture.Client.Query();
	Message = Fixture.Reply();
	Message.Result = ENavigationPolygonRecordingResult::Unavailable;
	Message.Reason = ENavigationPolygonRecordingReason::ChannelUnavailable;
	Message.bChannelAvailable = false;
	Fixture.Receive(Message);
	TestEqual(TEXT("Explicit channel unavailability is unsupported"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Unsupported);
	Fixture.Client.Query();
	Message = Fixture.Reply();
	Message.Result = ENavigationPolygonRecordingResult::Rejected;
	Message.Reason = ENavigationPolygonRecordingReason::ApplyFailed;
	Fixture.Receive(Message);
	TestEqual(TEXT("Apply failure remains visible"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Failed);
	TestEqual(TEXT("Apply failure reason"), Fixture.Client.GetStatus().Reason,
		ENavigationPolygonRecordingReason::ApplyFailed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonCorrelationTest,
	"System.Navigation.Insights.Editor.RecordingControl.QueryMutationCorrelation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonCorrelationTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	FNavigationPolygonRecordingStatusMessage Mutation = Fixture.Reply(false, false, true);
	Fixture.Receive(Mutation);
	Fixture.Client.Query();
	const FGuid QueryId = Fixture.Sent.Last().RequestId;
	TestFalse(TEXT("Pathfind does not mutate"), Fixture.Sent.Last().bSetEnabled);
	FNavigationPolygonRecordingStatusMessage Query = Fixture.Reply(false, false, true);
	Mutation.StateRevision = ++Fixture.Revision;
	Mutation.bRecordingStarted = true;
	Mutation.bChannelEnabled = true;
	Mutation.Reason = ENavigationPolygonRecordingReason::None;
	Fixture.Receive(Mutation);
	TestTrue(TEXT("Mutation lifecycle remains correlated during a status request"), Fixture.Client.GetStatus().bEnabled);
	TestTrue(TEXT("Lifecycle cannot complete the status request"), Fixture.Client.GetStatus().bPending);
	TestEqual(TEXT("Separate status request identity"), Query.RequestId, QueryId);
	Fixture.Receive(Query);
	TestFalse(TEXT("An overtaken status request settles using newer lifecycle readback"), Fixture.Client.GetStatus().bPending);
	TestEqual(TEXT("An overtaken status request cannot lower the retained revision"),
		Fixture.Client.GetStatus().StateRevision, Mutation.StateRevision);
	TestTrue(TEXT("An overtaken status request cannot replace newer lifecycle readback"), Fixture.Client.GetStatus().bEnabled);
	const int32 SendsBeforeRetry = Fixture.Sent.Num();
	Fixture.Advance(1.);
	TestEqual(TEXT("A settled overtaken status request sends no retry"), Fixture.Sent.Num(), SendsBeforeRetry);
	Fixture.Client.Query();
	TestTrue(TEXT("A deliberate fresh query receives a new operation identity"), Fixture.Sent.Last().RequestId != QueryId);
	Fixture.Receive(Fixture.Reply(true, true, true));
	TestFalse(TEXT("A fresh status request settles its own operation"), Fixture.Client.GetStatus().bPending);
	TestEqual(TEXT("The fresh status request retains confirmed recording"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::On);
	Fixture.Client.Query();
	FNavigationPolygonRecordingStatusMessage OldReadback = Fixture.Reply(false, false, false);
	OldReadback.StateRevision = Fixture.Client.GetStatus().StateRevision;
	FNavigationPolygonRecordingStatusMessage NewReadback = Fixture.Reply(true, true, true);
	NewReadback.RequestId = FGuid::NewGuid();
	Fixture.Receive(NewReadback);
	Fixture.Receive(OldReadback);
	TestFalse(TEXT("A matching stale recovery query settles against the newer accepted status"), Fixture.Client.GetStatus().bPending);
	TestTrue(TEXT("A stale recovery query preserves the newer enabled state"), Fixture.Client.GetStatus().bEnabled);
	TestEqual(TEXT("A stale recovery query preserves the newer revision"), Fixture.Client.GetStatus().StateRevision, NewReadback.StateRevision);
	Mutation.StateRevision = ++Fixture.Revision;
	Mutation.bChannelEnabled = false;
	Mutation.bRecordingStarted = false;
	Mutation.Reason = ENavigationPolygonRecordingReason::AwaitingRecording;
	Fixture.Receive(Mutation);
	TestEqual(TEXT("Pathfind does not retire mutation lifecycle identity"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Armed);

	FControlFixture StartedWhilePending;
	StartedWhilePending.Bootstrap();
	StartedWhilePending.Client.SetDesired(true);
	const FNavigationPolygonRecordingStatusMessage Armed = StartedWhilePending.Reply(false, false, true);
	StartedWhilePending.Client.Query(true);
	const int32 BeforeArmedReply = StartedWhilePending.Sent.Num();
	StartedWhilePending.Receive(Armed);
	TestEqual(TEXT("Recording-start reapply survives a pending mutation reply"),
		StartedWhilePending.Sent.Num(), BeforeArmedReply + 1);
	TestTrue(TEXT("The recording-start reapply remains a mutation"), StartedWhilePending.Sent.Last().bSetEnabled);
	StartedWhilePending.Receive(StartedWhilePending.Reply(true, true, true));
	TestEqual(TEXT("The reapply confirms recording after the start race"), StartedWhilePending.Client.GetStatus().State,
		ENavigationPolygonControlState::On);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonStaleTest,
	"System.Navigation.Insights.Editor.RecordingControl.StaleSelectionEpochRevision",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonStaleTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	FNavigationPolygonRecordingStatusMessage Old = Fixture.Reply();
	const uint64 OldGeneration = Fixture.Client.GetGeneration();
	Fixture.Client.Select(FGuid());
	Fixture.Client.Select(Fixture.Instance);
	Fixture.Client.Receive(Old, OldGeneration);
	TestFalse(TEXT("Retired selection cannot bootstrap"), Fixture.Client.GetStatus().SessionId.IsValid());
	Fixture.Bootstrap();
	const uint64 ConfirmedRevision = Fixture.Client.GetStatus().StateRevision;
	Fixture.Client.SetDesired(true);
	FNavigationPolygonRecordingStatusMessage Current = Fixture.Reply(true, true, true);
	Current.StateRevision = ConfirmedRevision - 1;
	Fixture.Receive(Current);
	TestTrue(TEXT("Lower revision cannot complete mutation"), Fixture.Client.GetStatus().bPending);
	Current.StateRevision = ConfirmedRevision;
	Fixture.Receive(Current);
	TestTrue(TEXT("Equal revision in the same session cannot complete mutation"), Fixture.Client.GetStatus().bPending);
	Current.StateRevision = ++Fixture.Revision;
	Fixture.Receive(Current);
	const uint64 PriorEpoch = Fixture.Client.GetGeneration();
	Fixture.Client.TransportChanged(true);
	Current.StateRevision = ++Fixture.Revision;
	Fixture.Client.Receive(Current, PriorEpoch);
	TestFalse(TEXT("Retired bus callback cannot confirm"), Fixture.Client.GetStatus().bConfirmed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonIdentityMismatchTest,
	"System.Navigation.Insights.Editor.RecordingControl.IdentityMismatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonIdentityMismatchTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	FNavigationPolygonRecordingStatusMessage Message = Fixture.Reply();
	Message.InstanceId = FGuid::NewGuid();
	Message.Reason = ENavigationPolygonRecordingReason::IdentityMismatch;
	Message.Result = ENavigationPolygonRecordingResult::Rejected;
	Fixture.Receive(Message);
	TestFalse(TEXT("Mismatch does not supply bootstrap identity"), Fixture.Client.GetStatus().SessionId.IsValid());
	TestTrue(TEXT("Another runtime's rejection leaves the request pending"), Fixture.Client.GetStatus().bPending);
	Fixture.Bootstrap();
	TestTrue(TEXT("Selected runtime still bootstraps after another runtime rejects"),
		Fixture.Client.GetStatus().SessionId == Fixture.Session);
	Fixture.Client.SetDesired(true);
	Message = Fixture.Reply();
	Message.InstanceId = FGuid::NewGuid();
	Message.SessionId = FGuid::NewGuid();
	Message.Reason = ENavigationPolygonRecordingReason::IdentityMismatch;
	Message.Result = ENavigationPolygonRecordingResult::Rejected;
	Fixture.Receive(Message);
	TestEqual(TEXT("Another runtime's rejection cannot fail a mutation"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Pending);
	Fixture.Receive(Fixture.Reply(true, true, true));
	TestEqual(TEXT("Selected runtime confirms after another runtime rejects"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::On);
	Fixture.Client.SetDesired(false);
	Message = Fixture.Reply();
	Message.SessionId = FGuid::NewGuid();
	Fixture.Receive(Message);
	TestEqual(TEXT("Mismatch cannot poison confirmed session"), Fixture.Client.GetStatus().SessionId, Fixture.Session);
	TestEqual(TEXT("Mismatch reports failure"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Failed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonExpirationTest,
	"System.Navigation.Insights.Editor.RecordingControl.SelectionExpiration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonExpirationTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	const FNavigationPolygonRecordingStatusMessage Delayed = Fixture.Reply(true, true, true);
	Fixture.Client.Select(FGuid());
	const int32 Sends = Fixture.Sent.Num();
	TestFalse(TEXT("Expired or wrapper target rejects mutation"), Fixture.Client.SetDesired(false));
	Fixture.Receive(Delayed);
	Fixture.Advance(12.);
	TestEqual(TEXT("Invalid target never sends"), Fixture.Sent.Num(), Sends);
	TestFalse(TEXT("Expired target clears success"), Fixture.Client.GetStatus().bConfirmed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonDeadlineTest,
	"System.Navigation.Insights.Editor.RecordingControl.RetryDeadline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonDeadlineTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	const FGuid Operation = Fixture.Sent[0].RequestId;
	Fixture.Advance(0.99);
	TestEqual(TEXT("No early retry"), Fixture.Sent.Num(), 1);
	Fixture.Advance(1.);
	TestEqual(TEXT("Retry at one second"), Fixture.Sent.Num(), 2);
	Fixture.Advance(2.99);
	TestEqual(TEXT("No early third send"), Fixture.Sent.Num(), 2);
	Fixture.Advance(3.);
	TestEqual(TEXT("Retry at three seconds"), Fixture.Sent.Num(), 3);
	Fixture.Advance(9.99);
	TestTrue(TEXT("Deadline remains pending until ten seconds"), Fixture.Client.GetStatus().bPending);
	Fixture.Advance(10.);
	Fixture.Advance(100.);
	TestEqual(TEXT("Three sends maximum"), Fixture.Sent.Num(), 3);
	if (Fixture.Sent.IsValidIndex(2))
	{
		TestEqual(TEXT("Retry retains operation identity"), Fixture.Sent[2].RequestId, Operation);
	}
	TestEqual(TEXT("Silence is timeout"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::TimedOut);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonCoalesceTest,
	"System.Navigation.Insights.Editor.RecordingControl.RapidClicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonCoalesceTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	Fixture.Client.SetDesired(false);
	Fixture.Client.SetDesired(true);
	Fixture.Client.SetDesired(false);
	TestEqual(TEXT("Only one mutation is in flight"), Fixture.Sent.Num(), 2);
	Fixture.Receive(Fixture.Reply(true, true, true));
	TestEqual(TEXT("One coalesced final mutation"), Fixture.Sent.Num(), 3);
	TestFalse(TEXT("Final intent is off"), Fixture.Sent.Last().bEnabled);
	Fixture.Receive(Fixture.Reply(false, true, false));
	TestFalse(TEXT("Final readback off"), Fixture.Client.GetStatus().bEnabled);
	TestFalse(TEXT("Coalesced operation settled"), Fixture.Client.GetStatus().bPending);

	FControlFixture Failure;
	Failure.Bootstrap();
	Failure.Client.SetDesired(true);
	Failure.Client.SetDesired(false);
	FNavigationPolygonRecordingStatusMessage Rejected = Failure.Reply(false, false, false);
	Rejected.Result = ENavigationPolygonRecordingResult::Rejected;
	Rejected.StateRevision = Failure.Client.GetStatus().StateRevision;
	Failure.Receive(Rejected);
	TestFalse(TEXT("Failure with a newer preference queries status once"), Failure.Sent.Last().bSetEnabled);
	Failure.Receive(Failure.Reply(true, true, true));
	TestTrue(TEXT("Recovery replays the newest mutation"), Failure.Sent.Last().bSetEnabled);
	TestFalse(TEXT("Recovery preserves the newest off preference"), Failure.Sent.Last().bEnabled);
	Failure.Receive(Failure.Reply(false, true, false));
	TestFalse(TEXT("Recovered preference settles"), Failure.Client.GetStatus().bPending);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonLateDeadlineTest,
	"System.Navigation.Insights.Editor.RecordingControl.DeadlineRejectsLateReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonLateDeadlineTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	const FNavigationPolygonRecordingStatusMessage Late = Fixture.Reply(true, true, true);
	Fixture.Now = 10.;
	Fixture.Receive(Late);
	TestEqual(TEXT("Late reply cannot beat the hard deadline before the next tick"),
		Fixture.Client.GetStatus().State, ENavigationPolygonControlState::TimedOut);
	TestFalse(TEXT("Late reply cannot restore success"), Fixture.Client.GetStatus().bConfirmed);
	Fixture.Client.SetDesired(false);
	TestFalse(TEXT("Deliberate retry recovers with a status request"), Fixture.Sent.Last().bSetEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonRecoveryTest,
	"System.Navigation.Insights.Editor.RecordingControl.TimeoutQueryRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonRecoveryTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	const FNavigationPolygonRecordingStatusMessage Delayed = Fixture.Reply(true, true, true);
	Fixture.Advance(10.);
	Fixture.Client.SetDesired(false);
	TestFalse(TEXT("Opposite intent first requests status after timeout"), Fixture.Sent.Last().bSetEnabled);
	const int32 BeforeReply = Fixture.Sent.Num();
	Fixture.Receive(Delayed);
	TestEqual(TEXT("Delayed timeout mutation cannot settle recovery"), Fixture.Sent.Num(), BeforeReply);
	TestTrue(TEXT("Recovery remains pending"), Fixture.Client.GetStatus().bPending);
	Fixture.Receive(Fixture.Reply(true, true, true));
	TestTrue(TEXT("Recovery then sends latest mutation"), Fixture.Sent.Last().bSetEnabled);
	TestFalse(TEXT("Recovery sends final off preference"), Fixture.Sent.Last().bEnabled);
	Fixture.Receive(Fixture.Reply(false, true, false));
	const uint64 PreviousRevision = Fixture.Client.GetStatus().StateRevision;
	Fixture.Client.TransportChanged(false);
	Fixture.Session = FGuid::NewGuid();
	Fixture.Runtime = FGuid::NewGuid();
	Fixture.Revision = 0;
	Fixture.Client.TransportChanged(true);
	TestEqual(TEXT("Restart recovery keeps the selected instance"), Fixture.Sent.Last().InstanceId, Fixture.Instance);
	TestFalse(TEXT("Restart recovery requests status without the old session"), Fixture.Sent.Last().SessionId.IsValid());
	const FNavigationPolygonRecordingStatusMessage Restarted = Fixture.Reply();
	TestTrue(TEXT("Restarted runtime begins below the retained revision"), Restarted.StateRevision < PreviousRevision);
	Fixture.Receive(Restarted);
	TestEqual(TEXT("Recovery adopts the restarted runtime's session"), Fixture.Client.GetStatus().SessionId, Fixture.Session);
	TestEqual(TEXT("Recovery resets the retained revision"), Fixture.Client.GetStatus().StateRevision, Restarted.StateRevision);
	TestTrue(TEXT("Restart recovery reapplies the preference"), Fixture.Sent.Last().bSetEnabled);
	TestEqual(TEXT("Preference targets the new session"), Fixture.Sent.Last().SessionId, Fixture.Session);
	Fixture.Receive(Fixture.Reply(false, true, false));
	TestFalse(TEXT("Restart recovery settles"), Fixture.Client.GetStatus().bPending);
	TestEqual(TEXT("Restart recovery confirms off"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Off);
	FControlFixture Overtaken;
	Overtaken.Bootstrap();
	Overtaken.Client.TransportChanged(false);
	Overtaken.Client.TransportChanged(true);
	const FNavigationPolygonRecordingStatusMessage OlderBootstrap = Overtaken.Reply();
	FNavigationPolygonRecordingStatusMessage NewerLifecycle = Overtaken.Reply(true, true, true);
	NewerLifecycle.RequestId = FGuid::NewGuid();
	Overtaken.Receive(NewerLifecycle);
	TestEqual(TEXT("Same-session recovery retains a newer external revision"),
		Overtaken.Client.GetStatus().StateRevision, NewerLifecycle.StateRevision);
	Overtaken.Receive(OlderBootstrap);
	TestEqual(TEXT("An older bootstrap cannot replace newer lifecycle state"),
		Overtaken.Client.GetStatus().StateRevision, NewerLifecycle.StateRevision);
	TestFalse(TEXT("An overtaken bootstrap settles without replacing newer lifecycle state"), Overtaken.Client.GetStatus().bPending);
	TestEqual(TEXT("The newer lifecycle state remains On"), Overtaken.Client.GetStatus().State,
		ENavigationPolygonControlState::On);
	FControlFixture ReusedIdentity;
	ReusedIdentity.Bootstrap();
	FNavigationPolygonRecordingStatusMessage BeforeRestart = ReusedIdentity.Reply();
	BeforeRestart.RequestId = FGuid::NewGuid();
	ReusedIdentity.Receive(BeforeRestart);
	TestTrue(TEXT("The reused identity starts above the restarted revision"),
		ReusedIdentity.Client.GetStatus().StateRevision > 1);
	ReusedIdentity.Client.TransportChanged(false);
	ReusedIdentity.Runtime = FGuid::NewGuid();
	ReusedIdentity.Revision = 0;
	ReusedIdentity.Client.TransportChanged(true);
	ReusedIdentity.Receive(ReusedIdentity.Reply());
	TestFalse(TEXT("Recovery with reused runtime identities settles at the restarted revision"),
		ReusedIdentity.Client.GetStatus().bPending);
	TestEqual(TEXT("Reused runtime identities can restart their revision"),
		ReusedIdentity.Client.GetStatus().StateRevision, uint64(1));
	BeforeRestart.StateRevision = 100;
	ReusedIdentity.Receive(BeforeRestart);
	TestEqual(TEXT("A predecessor cannot poison the restarted runtime revision"),
		ReusedIdentity.Client.GetStatus().StateRevision, uint64(1));
	ReusedIdentity.Client.SetDesired(true);
	ReusedIdentity.Receive(ReusedIdentity.Reply(true, true, true));
	TestFalse(TEXT("A mutation settles after rejecting the predecessor's status"),
		ReusedIdentity.Client.GetStatus().bPending);
	FControlFixture Mutation;
	Mutation.Bootstrap();
	Mutation.Client.SetDesired(true);
	const FNavigationPolygonRecordingStatusMessage OlderMutation = Mutation.Reply(true, true, true);
	FNavigationPolygonRecordingStatusMessage NewerStop = Mutation.Reply(false, false, true);
	NewerStop.RequestId = FGuid::NewGuid();
	Mutation.Receive(NewerStop);
	Mutation.Receive(OlderMutation);
	TestFalse(TEXT("An overtaken mutation acknowledgement settles its operation"), Mutation.Client.GetStatus().bPending);
	TestEqual(TEXT("An overtaken acknowledgement preserves the latest Armed state"),
		Mutation.Client.GetStatus().State, ENavigationPolygonControlState::Armed);
	TestFalse(TEXT("An overtaken acknowledgement preserves the stopped channel readback"), Mutation.Client.GetStatus().bEnabled);
	TestEqual(TEXT("An overtaken acknowledgement preserves the latest revision"),
		Mutation.Client.GetStatus().StateRevision, NewerStop.StateRevision);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonLateBusTest,
	"System.Navigation.Insights.Editor.RecordingControl.MissingLateDefaultBus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonLateBusTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Client.TransportChanged(false);
	Fixture.Sent.Reset();
	Fixture.Client.SetDesired(true);
	Fixture.Advance(1.);
	Fixture.Advance(3.);
	TestEqual(TEXT("Missing bus sends nothing"), Fixture.Sent.Num(), 0);
	Fixture.Advance(10.);
	TestEqual(TEXT("Missing bus has finite deadline"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::TimedOut);
	Fixture.Client.TransportChanged(true);
	if (!TestEqual(TEXT("Late installed or fallback transport bootstraps"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestFalse(TEXT("Reconnect starts with a status request"), Fixture.Sent.Last().bSetEnabled);
	Fixture.Receive(Fixture.Reply());
	TestTrue(TEXT("Reconnect revalidates retained intent"), Fixture.Sent.Last().bSetEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonShutdownTest,
	"System.Navigation.Insights.Editor.RecordingControl.EndpointRebuildShutdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonShutdownTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	FNavigationPolygonRecordingStatusMessage Delayed = Fixture.Reply(true, true, true);
	const uint64 Epoch = Fixture.Client.GetGeneration();
	Fixture.Client.TransportChanged(true);
	Fixture.Client.Receive(Delayed, Epoch);
	TestFalse(TEXT("Same-bus endpoint rebuild retires old callbacks"), Fixture.Client.GetStatus().bConfirmed);
	Fixture.Client.Shutdown();
	const int32 Sends = Fixture.Sent.Num();
	Fixture.Receive(Delayed);
	Fixture.Client.TransportChanged(true);
	Fixture.Client.Select(FGuid::NewGuid());
	Fixture.Advance(20.);
	TestFalse(TEXT("Shutdown rejects mutation"), Fixture.Client.SetDesired(true));
	TestEqual(TEXT("Shutdown callbacks send nothing"), Fixture.Sent.Num(), Sends);
	TestFalse(TEXT("Shutdown clears success"), Fixture.Client.GetStatus().bConfirmed);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorPolygonRestartTest,
	"System.Navigation.Insights.Editor.RecordingControl.RecordResetReapplyStop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorPolygonRestartTest::RunTest(const FString&)
{
	using namespace UE::Navigation::Rewind::Tests;
	FControlFixture Fixture;
	Fixture.Bootstrap();
	Fixture.Client.SetDesired(true);
	FNavigationPolygonRecordingStatusMessage Lifecycle = Fixture.Reply(false, false, true);
	Fixture.Receive(Lifecycle);
	Fixture.Client.Query(true);
	TestFalse(TEXT("Requester transition cannot prove recording started"), Fixture.Client.GetStatus().bConfirmed);
	Fixture.Receive(Fixture.Reply(false, false, true));
	TestTrue(TEXT("Record revalidates desired state"), Fixture.Sent.Last().bSetEnabled);
	Lifecycle = Fixture.Reply(false, false, true);
	Fixture.Receive(Lifecycle);
	TestEqual(TEXT("Reset remains armed until actual start"), Fixture.Client.GetStatus().State,
		ENavigationPolygonControlState::Armed);
	Lifecycle.StateRevision = ++Fixture.Revision;
	Lifecycle.bChannelEnabled = true;
	Lifecycle.bRecordingStarted = true;
	Lifecycle.Reason = ENavigationPolygonRecordingReason::None;
	Fixture.Receive(Lifecycle);
	TestTrue(TEXT("Post-reset hook confirms on"), Fixture.Client.GetStatus().bEnabled);
	Lifecycle.StateRevision = ++Fixture.Revision;
	Lifecycle.bChannelEnabled = false;
	Lifecycle.bRecordingStarted = false;
	Lifecycle.Reason = ENavigationPolygonRecordingReason::AwaitingRecording;
	Fixture.Receive(Lifecycle);
	TestFalse(TEXT("Stop confirms actual off"), Fixture.Client.GetStatus().bEnabled);
	TestTrue(TEXT("Stop retains preference"), Fixture.Client.GetStatus().bDesiredEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonLocalReadbackTest,
	"System.Navigation.Insights.Editor.RecordingControl.LocalDirectNoBusReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonLocalReadbackTest::RunTest(const FString&)
{
	FNavigationPolygonRecordingRequestMessage Query;
	Query.RequestId = FGuid::NewGuid();
	Query.InstanceId = FApp::GetInstanceId();
	Query.SessionId = FApp::GetSessionId();
	Query.bSetEnabled = false;
	const FNavigationPolygonRecordingStatusMessage Reply =
		UE::NavigationInsights::ApplyLocalPolygonRecordingRequest(Query);
	TestEqual(TEXT("Direct reply keeps request identity"), Reply.RequestId, Query.RequestId);
	if (Reply.Reason == ENavigationPolygonRecordingReason::RecordingUnavailable)
	{
		TestEqual(TEXT("Absent owner is explicitly unavailable"), Reply.Result,
			ENavigationPolygonRecordingResult::Unavailable);
		TestFalse(TEXT("Absent owner cannot confirm a channel"), Reply.bChannelAvailable);

		return true;
	}

	TestEqual(TEXT("Direct reply names current process"), Reply.InstanceId, Query.InstanceId);
	TestEqual(TEXT("Direct reply names current session"), Reply.SessionId, Query.SessionId);
	struct FReadback
	{
		bool bAvailable = false;
		bool bEnabled = false;
	};

	FReadback Actual;
	UE::Trace::EnumerateChannels(
		[](const UE::Trace::FChannelInfo& Channel, void* User)
		{
			if (FCStringAnsi::Strcmp(Channel.Name, "NavigationTilesChannel") == 0)
			{
				FReadback& Readback = *static_cast<FReadback*>(User);
				Readback.bAvailable = true;
				Readback.bEnabled = Channel.bIsEnabled;

				return false;
			}

			return true;
		}, &Actual);
	TestEqual(TEXT("Direct owner enumerates exact channel availability"),
		Reply.bChannelAvailable, Actual.bAvailable);
	TestEqual(TEXT("Direct owner returns actual channel readback"),
		Reply.bChannelEnabled, Actual.bEnabled);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonSynchronousTest,
	"System.Navigation.Insights.Editor.RecordingControl.SynchronousReplyDuplicate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonSynchronousTest::RunTest(const FString&)
{
	FNavigationPolygonControlClient* ClientPointer = nullptr;
	FGuid Session = FGuid::NewGuid();
	uint64 Revision = 0;
	int32 Sends = 0;
	FNavigationPolygonRecordingStatusMessage LastReply;
	LastReply.RuntimeId = FGuid::NewGuid();
	FNavigationPolygonControlClient Client([]()
		{
			return 0.;
		},
		[&ClientPointer, &Session, &Revision, &Sends, &LastReply](
			const FNavigationPolygonRecordingRequestMessage& Request)
		{
			++Sends;
			LastReply.RequestId = Request.RequestId;
			LastReply.InstanceId = Request.InstanceId;
			LastReply.SessionId = Session;
			LastReply.StateRevision = ++Revision;
			LastReply.Result = ENavigationPolygonRecordingResult::Accepted;
			LastReply.Reason = ENavigationPolygonRecordingReason::None;
			LastReply.bChannelAvailable = true;
			LastReply.bChannelEnabled = Request.bSetEnabled && Request.bEnabled;
			LastReply.bRecordingStarted = true;
			LastReply.bDesiredEnabled = Request.bEnabled;
			ClientPointer->Receive(LastReply, ClientPointer->GetGeneration());
		});
	ClientPointer = &Client;
	Client.TransportChanged(true);
	Client.Select(FGuid::NewGuid());
	TestFalse(TEXT("Synchronous bootstrap settles without a bus"), Client.GetStatus().bPending);
	Client.SetDesired(true);
	TestTrue(TEXT("Synchronous mutation confirms actual on"), Client.GetStatus().bEnabled);
	const uint64 ConfirmedRevision = Client.GetStatus().StateRevision;
	Client.Receive(LastReply, Client.GetGeneration());
	TestEqual(TEXT("Duplicate broadcast keeps revision"), Client.GetStatus().StateRevision,
		ConfirmedRevision);
	TestEqual(TEXT("Duplicate broadcast sends no extra operation"), Sends, 2);
	TestFalse(TEXT("Duplicate broadcast does not create pending work"), Client.GetStatus().bPending);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPIECameraViewpointTest,
	"System.Navigation.Insights.Editor.RecordingControl.PlayViewportRevokesEditorCameraAndSimulateRetainsIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPIECameraViewpointTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("Plain editor records its camera"), FNavigationRecordingControl::ShouldRecordEditorCamera(false, false));
	TestFalse(TEXT("Active PIE play viewport uses player viewpoints"),
		FNavigationRecordingControl::ShouldRecordEditorCamera(true, false));
	TestTrue(TEXT("Simulate retains the editor camera"), FNavigationRecordingControl::ShouldRecordEditorCamera(true, true));
	TArray<FNavigationPolygonRecordingViewpointMessage> Messages;
	FNavigationCameraViewpointSender Sender([&Messages](const FNavigationPolygonRecordingViewpointMessage& Message)
	{
		Messages.Add(Message);
	});
	FNavigationPolygonControlStatus Status;
	Status.State = ENavigationPolygonControlState::On;
	Status.InstanceId = FGuid::NewGuid();
	Status.SessionId = FGuid::NewGuid();
	Status.RuntimeId = FGuid::NewGuid();
	Sender.Tick(0., 1., Status, FVector(100., 200., 300.));
	Sender.Tick(1., 1., Status, {});
	if (TestEqual(TEXT("Entering play sends one revocation after the recorded camera"), Messages.Num(), 2))
	{
		TestEqual(TEXT("Revocation drops the runtime lifetime immediately"), Messages[1].LifetimeSeconds, 0.f);
		TestEqual(TEXT("Revocation addresses the editor whose camera was retained"),
			Messages[1].EditorInstanceId, Messages[0].EditorInstanceId);
	}

	Sender.Tick(2., 1., Status, {});
	TestEqual(TEXT("Play view sends no repeated editor-camera samples"), Messages.Num(), 2);
	Sender.Tick(3., 1., Status, FVector(400., 500., 600.));
	TestEqual(TEXT("Returning to editor or Simulate resumes immediately"), Messages.Num(), 3);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCameraViewpointTest,
	"System.Navigation.Insights.Editor.RecordingControl.CameraViewpointSchedule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCameraViewpointTest::RunTest(const FString&)
{
	TArray<FNavigationPolygonRecordingViewpointMessage> Sent;
	FNavigationCameraViewpointSender Sender([&Sent](const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
		{
			Sent.Add(Viewpoint);
		});
	FNavigationPolygonControlStatus Status;
	Status.State = ENavigationPolygonControlState::On;
	Status.InstanceId = FGuid::NewGuid();
	Status.SessionId = FGuid::NewGuid();
	Status.RuntimeId = FGuid::NewGuid();
	const double Interval = 2.;
	const FVector Start(100., 200., 300.);
	const FVector Small(FNavigationCameraViewpointSender::MinimumMove * 0.5, 0., 0.);
	const FVector Large(FNavigationCameraViewpointSender::MinimumMove * 1.5, 0., 0.);

	Sender.Tick(0., Interval, Status, Start);
	if (!TestEqual(TEXT("Recording polygons sends the camera at once"), Sent.Num(), 1))
	{
		return false;
	}

	TestEqual(TEXT("The viewpoint names the selected runtime"), Sent[0].InstanceId, Status.InstanceId);
	TestEqual(TEXT("The viewpoint names the selected session"), Sent[0].SessionId, Status.SessionId);
	TestEqual(TEXT("The viewpoint names the selected process"), Sent[0].RuntimeId, Status.RuntimeId);
	TestEqual(TEXT("The viewpoint names this editor"), Sent[0].EditorInstanceId, FApp::GetInstanceId());
	TestEqual(TEXT("The viewpoint carries the camera location"), Sent[0].Location, Start);
	TestEqual(TEXT("The runtime keeps it for a few missed intervals"), Sent[0].LifetimeSeconds,
		static_cast<float>(Interval * FNavigationCameraViewpointSender::LifetimeIntervals));

	Sender.Tick(1.5, Interval, Status, Start + Large);
	TestEqual(TEXT("A move inside the interval waits"), Sent.Num(), 1);
	Sender.Tick(2., Interval, Status, Start + Small);
	TestEqual(TEXT("A move under the threshold sends nothing"), Sent.Num(), 1);
	Sender.Tick(2.25, Interval, Status, Start + Large);
	if (TestEqual(TEXT("A move over the threshold sends after the interval"), Sent.Num(), 2))
	{
		TestEqual(TEXT("The moved location is sent"), Sent[1].Location, Start + Large);
	}

	const double Refresh = 2.25 + Interval * FNavigationCameraViewpointSender::RefreshIntervals;
	Sender.Tick(Refresh - 0.25, Interval, Status, Start + Large);
	TestEqual(TEXT("An unmoved camera waits for the refresh"), Sent.Num(), 2);
	Sender.Tick(Refresh, Interval, Status, Start + Large);
	TestEqual(TEXT("An unmoved camera refreshes before the runtime drops it"), Sent.Num(), 3);
	TestTrue(TEXT("The refresh comes before the lifetime ends"),
		FNavigationCameraViewpointSender::RefreshIntervals < FNavigationCameraViewpointSender::LifetimeIntervals);

	FNavigationPolygonControlStatus Off = Status;
	Off.State = ENavigationPolygonControlState::Off;
	Sender.Tick(Refresh + 10., Interval, Off, Start);
	if (TestEqual(TEXT("Stopping polygons releases the camera"), Sent.Num(), 4))
	{
		TestEqual(TEXT("The release removes the old viewpoint"), Sent[3].LifetimeSeconds, 0.f);
		TestEqual(TEXT("The release names the old runtime"), Sent[3].InstanceId, Status.InstanceId);
		TestEqual(TEXT("The release names the old session"), Sent[3].SessionId, Status.SessionId);
	}
	Sender.Tick(Refresh + 10.25, 0., Status, Start);
	TestEqual(TEXT("A zero interval sends no additional release"), Sent.Num(), 4);
	Sender.Tick(Refresh + 10.5, Interval, Status, TOptional<FVector>());
	TestEqual(TEXT("An absent camera sends no additional release"), Sent.Num(), 4);
	Sender.Tick(Refresh + 10.75, Interval, Status, Start + Large);
	TestEqual(TEXT("Recording again sends at once"), Sent.Num(), 5);

	FNavigationPolygonControlStatus Other = Status;
	Other.InstanceId = FGuid::NewGuid();
	Sender.Tick(Refresh + 11., Interval, Other, Start + Large);
	if (TestEqual(TEXT("A new target releases the old camera and sends at once"), Sent.Num(), 7))
	{
		TestEqual(TEXT("Target replacement removes the old viewpoint"), Sent[5].LifetimeSeconds, 0.f);
		TestEqual(TEXT("Target replacement releases the old runtime"), Sent[5].InstanceId, Status.InstanceId);
		TestEqual(TEXT("The new target is named"), Sent[6].InstanceId, Other.InstanceId);
		TestTrue(TEXT("The new target receives a live viewpoint"), Sent[6].LifetimeSeconds > 0.f);
	}
	const FGuid PreviousRuntime = Other.RuntimeId;
	Other.RuntimeId = FGuid::NewGuid();
	Sender.Tick(Refresh + 11.25, Interval, Other, Start + Large);
	if (TestEqual(TEXT("Reused application IDs still replace the targeted runtime"), Sent.Num(), 9))
	{
		TestEqual(TEXT("The old process receives its revocation"), Sent[7].RuntimeId, PreviousRuntime);
		TestEqual(TEXT("The new process receives the camera immediately"), Sent[8].RuntimeId, Other.RuntimeId);
	}

	IConsoleVariable* const IntervalVariable = IConsoleManager::Get().FindConsoleVariable(
		TEXT("NavigationRewind.CameraViewpointInterval"));
	if (!TestNotNull(TEXT("The interval setting exists"), IntervalVariable))
	{
		return false;
	}

	const float OriginalInterval = IntervalVariable->GetFloat();
	const uint32 OriginalPriority = IntervalVariable->GetFlags() & ECVF_SetByMask;
	ON_SCOPE_EXIT
	{
		IntervalVariable->Set(OriginalInterval, static_cast<EConsoleVariableFlags>(OriginalPriority));
	};
	IntervalVariable->Set(2.f, static_cast<EConsoleVariableFlags>(OriginalPriority));
	TestEqual(TEXT("The interval follows the setting"), FNavigationRecordingControl::GetCameraViewpointInterval(), 2.);
	IntervalVariable->Set(0.f, static_cast<EConsoleVariableFlags>(OriginalPriority));
	TestEqual(TEXT("Zero disables camera viewpoints"), FNavigationRecordingControl::GetCameraViewpointInterval(), 0.);
	IntervalVariable->Set(-1.f, static_cast<EConsoleVariableFlags>(OriginalPriority));
	TestEqual(TEXT("A negative interval disables camera viewpoints"), FNavigationRecordingControl::GetCameraViewpointInterval(), 0.);
	IntervalVariable->Set(100.f, static_cast<EConsoleVariableFlags>(OriginalPriority));
	TestEqual(TEXT("Long intervals are capped"), FNavigationRecordingControl::GetCameraViewpointInterval(), 10.);
	TestEqual(TEXT("Interval checks preserve the setting's priority"), IntervalVariable->GetFlags() & ECVF_SetByMask, OriginalPriority);
	Sent.Reset();
	FNavigationCameraViewpointSender ShortIntervalSender([&Sent](const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
	{
		Sent.Add(Viewpoint);
	});
	ShortIntervalSender.Tick(0., 0.01, Status, Start);
	if (TestEqual(TEXT("A short positive interval sends initially"), Sent.Num(), 1))
	{
		TestEqual(TEXT("The lifetime uses the actual controller cadence"), Sent[0].LifetimeSeconds,
			static_cast<float>(FNavigationCameraViewpointSender::ControllerTickInterval * FNavigationCameraViewpointSender::LifetimeIntervals));
	}
	ShortIntervalSender.Tick(0.25, 0.01, Status, Start);
	TestEqual(TEXT("A stationary short-interval viewpoint waits for its refresh"), Sent.Num(), 1);
	ShortIntervalSender.Tick(0.75, 0.01, Status, Start);
	TestEqual(TEXT("A short-interval viewpoint refreshes before its lifetime ends"), Sent.Num(), 2);
	ShortIntervalSender.Tick(1., 10., Status, Start);
	if (TestEqual(TEXT("Increasing the interval refreshes the lifetime immediately"), Sent.Num(), 3))
	{
		TestEqual(TEXT("The increased interval publishes its new lifetime"), Sent.Last().LifetimeSeconds, 50.f);
	}
	ShortIntervalSender.Tick(1.25, 0.01, Status, Start);
	TestEqual(TEXT("Decreasing the interval also refreshes immediately"), Sent.Num(), 4);
	ShortIntervalSender.Tick(1.5, 0., Status, Start);
	if (TestEqual(TEXT("Disabling the interval revokes the available camera"), Sent.Num(), 5))
	{
		TestEqual(TEXT("Interval disable removes the viewpoint immediately"), Sent.Last().LifetimeSeconds, 0.f);
	}

	ShortIntervalSender.Tick(1.75, 0., Status, Start);
	TestEqual(TEXT("A disabled interval revokes only once"), Sent.Num(), 5);
	ShortIntervalSender.Tick(2., 0.01, Status, Start);
	TestEqual(TEXT("Reenabling the interval publishes the available camera"), Sent.Num(), 6);
	ShortIntervalSender.Tick(2.25, -1., Status, Start);
	if (TestEqual(TEXT("A negative interval also revokes the camera"), Sent.Num(), 7))
	{
		TestEqual(TEXT("Negative interval removal has zero lifetime"), Sent.Last().LifetimeSeconds, 0.f);
	}

	return !HasAnyErrors();
}


#endif
