// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMesh/NavigationTileDebug.h"

#include "ObjectTraceDefines.h"
#include "Trace/Trace.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED

#include "Detour/DetourAlloc.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavMeshBuilder.h"
#include "Detour/DetourStatus.h"
#include "Containers/StringConv.h"
#include "Engine/World.h"
#include "Engine/WorldInitializationValues.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "HAL/UnrealMemory.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "NavigationDebugObserver.h"
#include "NavigationPathfindingTrace.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavigationPolygonRecordingControl.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshDirtyDebug.h"
#include "NavMesh/NavMeshDirtyStats.h"
#include "NavMesh/NavigationDebugRecordQueue.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "ObjectTrace.h"
#include "RHIShaderPlatform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

namespace UE::Navigation::Private
{
	class FViewerWindowTestGenerator : public FRecastNavMeshGenerator
	{
	public:
		explicit FViewerWindowTestGenerator(ARecastNavMesh& NavMesh)
			: FRecastNavMeshGenerator(NavMesh)
		{
		}

		using FRecastNavMeshGenerator::ConstructTiledNavMesh;
		using FRecastNavMeshGenerator::Init;
	};

	class FRecordingTestWorld
	{
	public:
		bool Initialize()
		{
			const UWorld::InitializationValues Values = UWorld::InitializationValues()
				.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
				.CreateAISystem(false).ShouldSimulatePhysics(false).CreateFXSystem(false);
			World = UWorld::CreateWorld(
				EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &Values);
			if (!World)
			{
				return false;
			}

			NavigationSystem = NewObject<UNavigationSystemV1>(World);
			World->SetNavigationSystem(NavigationSystem);
			NavMesh = World->SpawnActor<ARecastNavMesh>();
			if (!NavMesh)
			{
				return false;
			}

			NavigationSystem->NavDataSet.AddUnique(NavMesh);
			static_cast<ANavigationData&>(*NavMesh).OnRegistered();
			NavMesh->bFixedTilePoolSize = true;
			NavMesh->TilePoolSize = 16;
			NavMesh->TileNumberHardLimit = 16;
			NavMesh->bEnableProgressiveBuild = false;
			NavMesh->NavMeshOriginOffset = FVector(-100.125, 200.25, 30.5);

			return true;
		}

		~FRecordingTestWorld()
		{
			if (NavigationSystem && NavMesh)
			{
				NavigationSystem->UnregisterNavData(NavMesh);
				NavMesh->CleanUp();
			}

			if (World)
			{
				World->DestroyWorld(false);
			}
		}

		UWorld* World = nullptr;
		UNavigationSystemV1* NavigationSystem = nullptr;
		ARecastNavMesh* NavMesh = nullptr;
	};

	static bool AddTestTile(dtNavMesh& Mesh, int32 Layer, dtTileRef& OutReference, dtTileRef PreviousReference = 0,
		int32 TileX = 0, int32 TileY = 0)
	{
		const unsigned short Vertices[] = {0, 0, 0, 10, 0, 0, 0, 0, 10};
		const unsigned short Polygons[] = {0, 1, 2, 0xffff, 0xffff, 0xffff};
		const unsigned short Flags[] = {1};
		const unsigned char Areas[] = {0};
		dtNavMeshCreateParams Params = {};
		Params.verts = Vertices;
		Params.vertCount = 3;
		Params.polys = Polygons;
		Params.polyFlags = Flags;
		Params.polyAreas = Areas;
		Params.polyCount = 1;
		Params.nvp = 3;
		Params.tileLayer = Layer;
		Params.tileX = TileX;
		Params.tileY = TileY;
		Params.cs = 1.;
		Params.ch = 1.;
		Params.walkableHeight = 2.;
		Params.walkableRadius = 1.;
		Params.walkableClimb = 1.;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Params.bmin[Axis] = Mesh.m_params.orig[Axis];
			Params.bmax[Axis] = Params.bmin[Axis] + 10.;
		}

		unsigned char* Data = nullptr;
		int DataSize = 0;
		if (!dtCreateNavMeshData(&Params, &Data, &DataSize))
		{
			return false;
		}

		if (dtStatusFailed(Mesh.addTile(Data, DataSize, DT_TILE_FREE_DATA, PreviousReference, &OutReference)))
		{
			dtFree(Data, DT_ALLOC_PERM_TILE_DATA);

			return false;
		}

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationViewerWindowLifecycleTest,
	"System.Navigation.Insights.DirtyStats.ViewerWindowLifecycle",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationViewerWindowLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns the viewpoints; the isolated viewer test is skipped."));

		return true;
	}

	IConsoleVariable* const WindowVariable = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Tiles.WindowTiles"));
	if (!TestNotNull(TEXT("Window setting exists"), WindowVariable))
	{
		return false;
	}

	const int32 OriginalWindow = WindowVariable->GetInt();
	const bool bChannelWasEnabled = IsNavigationTileDebugEnabled();
	ClearNavigationEditorViewpoints();
	ON_SCOPE_EXIT
	{
		WindowVariable->SetWithCurrentPriority(OriginalWindow);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bChannelWasEnabled);
		ClearNavigationEditorViewpoints();
	};

	const UWorld::InitializationValues WorldInitializationValues = UWorld::InitializationValues()
		.AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false)
		.CreateAISystem(false).ShouldSimulatePhysics(false).SetTransactional(false);
	UWorld* const World = UWorld::CreateWorld(
		EWorldType::Game, false, NAME_None, nullptr, true, SP_NumPlatforms, &WorldInitializationValues);
	if (!TestNotNull(TEXT("Isolated viewer world exists"), World))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
	};
	ARecastNavMesh* const NavMesh = World->SpawnActor<ARecastNavMesh>();
	APlayerController* const PlayerController = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("Viewer navmesh exists"), NavMesh)
		|| !TestNotNull(TEXT("Viewing player exists"), PlayerController))
	{
		return false;
	}

	World->AddController(PlayerController);

	// A fixed pool supplies the real tile projection without project agents or generated geometry.
	NavMesh->bFixedTilePoolSize = true;
	NavMesh->TilePoolSize = 16;
	NavMesh->TileNumberHardLimit = 16;
	NavMesh->bEnableProgressiveBuild = false;
	NavMesh->NavMeshOriginOffset = FVector::ZeroVector;
	Private::FViewerWindowTestGenerator Generator(*NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The fixture constructs a real Detour mesh"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	World->ViewLocationsRenderedLastFrame = {FVector(100., 200., 300.), FVector(400., 500., 600.)};
	FVector PlayerLocation;
	FRotator PlayerRotation;
	PlayerController->GetPlayerViewPoint(PlayerLocation, PlayerRotation);
	int32 PlayerTileX = 0;
	int32 PlayerTileY = 0;
	if (!TestTrue(TEXT("The actual player viewpoint projects to tile coordinates"),
		NavMesh->GetNavMeshTileXY(PlayerLocation, PlayerTileX, PlayerTileY)))
	{
		return false;
	}

	const uint64 PlayerId = FObjectTrace::GetObjectId(PlayerController);
	const uint64 DebugView0 = uint64(1) << 63;
	const uint64 DebugView1 = DebugView0 | 1;
	WindowVariable->SetWithCurrentPriority(3);
	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	Recorder.Collect(*NavMesh, {}, 10., Records);
	TestTrue(TEXT("Disabled collection produces no records for valid viewers"), Records.IsEmpty());

	struct FWindowCapture
	{
		TArray<uint8> Data;
		ENavigationViewerKind Kind;
	};
	TMap<uint64, FWindowCapture> Captures;
	const auto ReadWindows = [this, &Records, &Captures](double ExpectedTime)
	{
		Captures.Reset();
		TMap<uint64, FNavigationViewerWindowDebugData> Windows;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind != ENavigationTileDebugRecordKind::ViewerWindow)
			{
				continue;
			}

			if (!TestEqual(TEXT("Viewer payload has the producer's copied layout"),
				Record.Data.Num(), static_cast<int32>(sizeof(FNavigationViewerWindowDebugData))))
			{
				continue;
			}

			FNavigationViewerWindowDebugData Window;
			FMemory::Memcpy(&Window, Record.Data.GetData(), sizeof(Window));
			TestEqual(TEXT("Collection keeps the original world recording time"),
				Record.TimeStamp, ExpectedTime);
			TestFalse(TEXT("A viewer is emitted only once per update"), Windows.Contains(Window.ViewerId));
			Windows.Add(Window.ViewerId, Window);
			if (Window.bActive)
			{
				TestFalse(TEXT("An active viewer captures a display name"), Record.ViewerSource.DisplayName.IsEmpty());
			}
			Captures.Add(Window.ViewerId, FWindowCapture{Record.Data, Record.ViewerSource.Kind});
		}

		return Windows;
	};
	const auto CheckRetry = [this, &Captures](const TMap<uint64, FWindowCapture>& Expected)
	{
		TestEqual(TEXT("A retry contains every lost viewer update"), Captures.Num(), Expected.Num());
		for (const TPair<uint64, FWindowCapture>& Capture : Expected)
		{
			const FWindowCapture* const Retry = Captures.Find(Capture.Key);
			if (!TestNotNull(TEXT("The lost viewer update is retried"), Retry))
			{
				continue;
			}

			TestTrue(TEXT("A retry preserves the original payload bytes"), Retry->Data == Capture.Value.Data);
			TestEqual(TEXT("A retry preserves the viewer kind"), Retry->Kind, Capture.Value.Kind);
		}
	};
	const auto WriteRecords = [NavMesh, &Records]()
	{
		StartNavigationDirtyDebugRecording();
		ON_SCOPE_EXIT
		{
			StopNavigationDirtyDebugRecording();
		};
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			WriteNavigationTileDebugRecord(*NavMesh, Record);
		}
	};
	const auto CheckWindow = [this](
		const TMap<uint64, FNavigationViewerWindowDebugData>& Windows,
		uint64 ViewerId, bool bExpectedActive, const FIntPoint& Center, int32 SideLength)
	{
		const FNavigationViewerWindowDebugData* const Window = Windows.Find(ViewerId);
		if (!TestNotNull(TEXT("The discovered viewer emits a window record"), Window))
		{
			return;
		}

		TestEqual(TEXT("Window active state matches the viewer lifecycle"), Window->bActive, bExpectedActive);
		TestEqual(TEXT("Window minimum contains the requested center"),
			Window->Minimum, Center - FIntPoint(SideLength / 2, SideLength / 2));
		TestEqual(TEXT("Window maximum uses inclusive tile coordinates"),
			Window->Maximum, Window->Minimum + FIntPoint(SideLength - 1, SideLength - 1));
	};
	const auto ProjectView = [this, NavMesh](const FVector& Location)
	{
		FIntPoint Center = FIntPoint::ZeroValue;
		TestTrue(TEXT("The rendered viewpoint projects to tile coordinates"),
			NavMesh->GetNavMeshTileXY(Location, Center.X, Center.Y));

		return Center;
	};

	if (!TestTrue(TEXT("The polygon trace channel enables"),
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	Recorder.Collect(*NavMesh, {}, 20., Records);
	TMap<uint64, FNavigationViewerWindowDebugData> Windows = ReadWindows(20.);
	TestEqual(TEXT("Enable emits a window for the player and both rendered views"), Windows.Num(), 3);
	CheckWindow(Windows, PlayerId, true, FIntPoint(PlayerTileX, PlayerTileY), 3);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 3);
	const FIntPoint SecondCenter = ProjectView(World->ViewLocationsRenderedLastFrame[1]);
	CheckWindow(Windows, DebugView1, true, SecondCenter, 3);
	if (const FWindowCapture* const Player = Captures.Find(PlayerId))
	{
		TestEqual(TEXT("A player window captures the player kind"), Player->Kind, ENavigationViewerKind::Player);
	}
	if (const FWindowCapture* const View = Captures.Find(DebugView0))
	{
		TestEqual(TEXT("A rendered window captures the rendered view kind"), View->Kind, ENavigationViewerKind::RenderedView);
	}
	const TMap<uint64, FWindowCapture> InitialCapture = Captures;

	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 21., Records);
	Windows = ReadWindows(20.);
	TestEqual(TEXT("Dropping initial output retries all stationary viewers"), Windows.Num(), 3);
	CheckRetry(InitialCapture);

	TArray<FNavigationTileDebugRecord> QueueCopy = Records;
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 22., Records);
	TestTrue(TEXT("A retained output copy prevents duplicate queued windows"), ReadWindows(22.).IsEmpty());

	QueueCopy.Reset();
	Recorder.Collect(*NavMesh, {}, 23., Records);
	Windows = ReadWindows(20.);
	CheckRetry(InitialCapture);

	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	WriteRecords();
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 24., Records);
	Windows = ReadWindows(20.);
	CheckRetry(InitialCapture);

	WriteRecords();
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 25., Records);
	TestTrue(TEXT("Writing the active windows stops stationary retries"), ReadWindows(25.).IsEmpty());

	World->ViewLocationsRenderedLastFrame[0] += FVector(NavMesh->TileSizeUU * 4., 0., 0.);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 26., Records);
	Windows = ReadWindows(26.);
	TestEqual(TEXT("A moved rendered view emits one update"), Windows.Num(), 1);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 3);
	TArray<FNavigationTileDebugRecord> PreviousMovement = MoveTemp(Records);
	World->ViewLocationsRenderedLastFrame[0] += FVector(NavMesh->TileSizeUU * 4., 0., 0.);
	Recorder.Collect(*NavMesh, {}, 26.5, Records);
	Windows = ReadWindows(26.5);
	TestEqual(TEXT("Movement supersedes the desired window while an older copy is queued"), Windows.Num(), 1);
	const TMap<uint64, FWindowCapture> LatestMovementCapture = Captures;
	for (const FNavigationTileDebugRecord& Record : PreviousMovement)
	{
		WriteNavigationTileDebugRecord(*NavMesh, Record);
	}

	PreviousMovement.Reset();
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 26.75, Records);
	Windows = ReadWindows(26.5);
	CheckRetry(LatestMovementCapture);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 3);
	WriteRecords();

	World->ViewLocationsRenderedLastFrame.SetNum(1);
	World->RemoveController(PlayerController);
	WindowVariable->SetWithCurrentPriority(5);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 27., Records);
	Windows = ReadWindows(27.);
	TestEqual(TEXT("Resize and disappearance emit each affected viewer once"), Windows.Num(), 3);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 5);
	CheckWindow(Windows, DebugView1, false, SecondCenter, 3);
	CheckWindow(Windows, PlayerId, false, FIntPoint(PlayerTileX, PlayerTileY), 3);
	const TMap<uint64, FWindowCapture> DisappearanceCapture = Captures;
	TArray<TWeakPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>> InactiveDeliveries;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind != ENavigationTileDebugRecordKind::ViewerWindow
			|| Record.Data.Num() != sizeof(FNavigationViewerWindowDebugData))
		{
			continue;
		}

		FNavigationViewerWindowDebugData Window;
		FMemory::Memcpy(&Window, Record.Data.GetData(), sizeof(Window));
		if (!Window.bActive)
		{
			InactiveDeliveries.Add(Record.ViewerWindowDelivery);
		}
	}

	TestEqual(TEXT("Both disappeared viewers have delivery state"), InactiveDeliveries.Num(), 2);
	for (const TWeakPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>& Delivery : InactiveDeliveries)
	{
		TestTrue(TEXT("An inactive window retains delivery state before writing"), Delivery.IsValid());
	}

	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 28., Records);
	Windows = ReadWindows(27.);
	CheckRetry(DisappearanceCapture);
	CheckWindow(Windows, DebugView1, false, SecondCenter, 3);
	CheckWindow(Windows, PlayerId, false, FIntPoint(PlayerTileX, PlayerTileY), 3);
	WriteRecords();
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29., Records);
	TestTrue(TEXT("Delivered inactive windows do not repeat"), ReadWindows(29.).IsEmpty());
	for (const TWeakPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe>& Delivery : InactiveDeliveries)
	{
		TestFalse(TEXT("Delivered inactive viewers release their canonical delivery state"), Delivery.IsValid());
	}

	const FGuid EditorInstanceId = FGuid::NewGuid();
	const FVector EditorLocation = World->ViewLocationsRenderedLastFrame[0] + FVector(0., NavMesh->TileSizeUU * 12., 0.);
	TestTrue(TEXT("The editor camera viewpoint is kept"),
		SetNavigationEditorViewpoint(EditorInstanceId, EditorLocation, 60., FPlatformTime::Seconds()));
	const uint64 EditorViewerId = GetNavigationEditorViewerId(EditorInstanceId);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29.25, Records);
	Windows = ReadWindows(29.25);
	TestEqual(TEXT("An editor viewpoint adds exactly one viewer"), Windows.Num(), 1);
	CheckWindow(Windows, EditorViewerId, true, ProjectView(EditorLocation), 5);
	if (const FWindowCapture* const Camera = Captures.Find(EditorViewerId))
	{
		TestEqual(TEXT("An editor window captures the camera kind"), Camera->Kind, ENavigationViewerKind::EditorCamera);
	}
	WriteRecords();
	ClearNavigationEditorViewpoints();
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29.5, Records);
	Windows = ReadWindows(29.5);
	TestEqual(TEXT("A dropped editor viewpoint closes only its window"), Windows.Num(), 1);
	CheckWindow(Windows, EditorViewerId, false, ProjectView(EditorLocation), 5);
	WriteRecords();
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29.75, Records);
	TestTrue(TEXT("A delivered editor window does not repeat"), ReadWindows(29.75).IsEmpty());

	Records.Reset();
	Recorder.CloseViewerWindows(29.8, Records);
	Windows = ReadWindows(29.8);
	TestEqual(TEXT("Closing before polygon recording stops ends the open window"), Windows.Num(), 1);
	CheckWindow(Windows, DebugView0, false, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 5);
	Records.Reset();
	Recorder.CloseViewerWindows(29.82, Records);
	TestTrue(TEXT("Closed windows are not closed twice"), Records.IsEmpty());
	Recorder.Collect(*NavMesh, {}, 29.84, Records);
	Windows = ReadWindows(29.84);
	TestEqual(TEXT("A collection while polygons stay on reopens the surviving viewer"), Windows.Num(), 1);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 5);
	WriteRecords();
	World->ViewLocationsRenderedLastFrame.Add(
		World->ViewLocationsRenderedLastFrame[0] + FVector(0., NavMesh->TileSizeUU * 8., 0.));
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29.86, Records);
	World->ViewLocationsRenderedLastFrame.SetNum(1);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 29.88, Records);
	Records.Reset();
	Recorder.CloseViewerWindows(29.9, Records);
	TMap<uint64, bool> Closed;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		FNavigationViewerWindowDebugData Window;
		if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow && Record.Data.Num() == sizeof(Window))
		{
			FMemory::Memcpy(&Window, Record.Data.GetData(), sizeof(Window));
			Closed.Add(Window.ViewerId, Window.bActive);
		}
	}

	TestEqual(TEXT("Closing covers the open viewer and a closure that was never written"), Closed.Num(), 2);
	TestTrue(TEXT("The open viewer closes"), Closed.Contains(DebugView0) && !Closed[DebugView0]);
	TestTrue(TEXT("The unwritten closure is kept"), Closed.Contains(DebugView1) && !Closed[DebugView1]);
	WriteRecords();
	Records.Reset();

	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 30., Records);
	TestTrue(TEXT("Stop produces no records"), Records.IsEmpty());
	TestEqual(TEXT("Channel stop releases tile and viewer container capacity"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder), uint64(0));
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	Recorder.Collect(*NavMesh, {}, 31., Records);
	Windows = ReadWindows(31.);
	TestEqual(TEXT("Re-enable emits the surviving stationary viewer again"), Windows.Num(), 1);
	CheckWindow(Windows, DebugView0, true, ProjectView(World->ViewLocationsRenderedLastFrame[0]), 5);
	TWeakPtr<FNavigationViewerWindowDeliveryToken, ESPMode::NotThreadSafe> PendingDelivery;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow)
		{
			PendingDelivery = Record.ViewerWindowDelivery;
		}
	}

	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	QueueCopy = MoveTemp(Records);
	Recorder.Collect(*NavMesh, {}, 32., Records);
	TestTrue(TEXT("Stop with a pending copy produces no records"), Records.IsEmpty());
	TestTrue(TEXT("A pending copy owns its delivery state after channel stop"), PendingDelivery.IsValid());
	QueueCopy.Reset();
	TestFalse(TEXT("Channel stop releases the canonical delivery reference"), PendingDelivery.IsValid());

	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	Recorder.Collect(*NavMesh, {}, 33., Records);
	Windows = ReadWindows(33.);
	TestEqual(TEXT("Re-enable after dropping stopped output republishes the viewer"), Windows.Num(), 1);
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow)
		{
			PendingDelivery = Record.ViewerWindowDelivery;
		}
	}

	TestTrue(TEXT("Active viewer recording owns allocated container storage"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder) > 0);
	Recorder.Reset();
	TestEqual(TEXT("Reset releases tile and viewer container capacity"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder), uint64(0));
	TestTrue(TEXT("A pending copy owns its delivery state after recorder reset"), PendingDelivery.IsValid());
	WriteRecords();
	Records.Reset();
	TestFalse(TEXT("Reset and output release free the delivery state"), PendingDelivery.IsValid());

	WindowVariable->SetWithCurrentPriority(63);
	for (const int32 ViewerCount : {1, 32, 128})
	{
		Recorder.Reset();
		World->ViewLocationsRenderedLastFrame.Init(FVector::ZeroVector, ViewerCount);
		Recorder.Collect(*NavMesh, {}, 40., Records);
		Windows = ReadWindows(40.);
		TestEqual(TEXT("Coincident centers retain every rendered viewer"), Windows.Num(), ViewerCount);
		WriteRecords();
		Records.Reset();
		const double StartedAt = FPlatformTime::Seconds();
		for (int32 Iteration = 0; Iteration < 10; ++Iteration)
		{
			Recorder.Collect(*NavMesh, {}, 41. + Iteration, Records);
			TestTrue(TEXT("Delivered stationary viewers do not repeat"),
				ReadWindows(41. + Iteration).IsEmpty());
			WriteRecords();
			Records.Reset();
		}

		AddInfo(FString::Printf(TEXT("ViewerEnumerationCost viewers=%d window=63 milliseconds_per_collect=%.6f"),
			ViewerCount, (FPlatformTime::Seconds() - StartedAt) * 100.));
		World->ViewLocationsRenderedLastFrame.Last() = FVector(1000000., 1000000., 0.);
		Recorder.Collect(*NavMesh, {}, 52., Records);
		Windows = ReadWindows(52.);
		TestEqual(TEXT("Moving one coincident viewer emits only its changed window"), Windows.Num(), 1);
		CheckWindow(Windows, DebugView0 | static_cast<uint64>(ViewerCount - 1), true,
			ProjectView(World->ViewLocationsRenderedLastFrame.Last()), 63);
		WriteRecords();
		Records.Reset();
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonEnqueueRetryTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.PolygonEnqueueRetry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonEnqueueRetryTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested() || IsNavigationTileDebugEnabled()
		|| IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active recording owns navigation state; this isolated fixture is skipped."));
		return true;
	}

	IConsoleVariable* const Window = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles"));
	IConsoleVariable* const Dedupe = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.HashDedupe"));
	if (!TestNotNull(TEXT("The window control exists"), Window)
		|| !TestNotNull(TEXT("The hash dedupe control exists"), Dedupe))
	{
		return false;
	}

	const int32 PreviousWindow = Window->GetInt();
	const int32 PreviousDedupe = Dedupe->GetInt();
	const bool bChannelWasEnabled = IsNavigationTileDebugEnabled();
	ON_SCOPE_EXIT
	{
		Window->SetWithCurrentPriority(PreviousWindow);
		Dedupe->SetWithCurrentPriority(PreviousDedupe);
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bChannelWasEnabled);
	};
	Window->SetWithCurrentPriority(1);
	Dedupe->SetWithCurrentPriority(1);
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("An isolated navmesh world exists"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("A real Detour tile pool exists"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("The navmesh exposes its actual Detour mesh"), Mesh))
	{
		return false;
	}

	dtTileRef FirstLayer = 0;
	dtTileRef SecondLayer = 0;
	if (!TestTrue(TEXT("The first concrete polygon layer is installed"), Private::AddTestTile(*Mesh, 0, FirstLayer))
		|| !TestTrue(TEXT("An unrelated layer is installed"), Private::AddTestTile(*Mesh, 1, SecondLayer)))
	{
		return false;
	}

	Fixture.World->ViewLocationsRenderedLastFrame = {
		FVector(-Mesh->m_params.orig[0] - 1., -Mesh->m_params.orig[2] - 1., Mesh->m_params.orig[1])};
	if (!TestTrue(TEXT("The real polygon channel enables"), UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	const dtMeshTile* const InvalidTile = Mesh->getTileAt(0, 0, 0);
	if (InvalidTile == nullptr || InvalidTile->header == nullptr)
	{
		AddError(TEXT("The retry control has a concrete tile header"));
		return false;
	}
	const int32 ValidVertexCount = InvalidTile->header->vertCount;
	// dtMeshHeader::vertCount is unsigned; zero makes the existing polygon indices invalid.
	InvalidTile->header->vertCount = 0;
	Recorder.Collect(*Fixture.NavMesh, {}, 9., Records);
	InvalidTile->header->vertCount = ValidVertexCount;
	TestFalse(TEXT("An invalid coordinate produces no partial layer snapshots"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
		}));
	TestEqual(TEXT("Validation failure schedules a stationary-view retry"),
		FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder), 1);
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 9.5, Records);
	TestFalse(TEXT("A failed coordinate waits before traversing even repaired tile data"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
		}));
	TestEqual(TEXT("The delayed retry remains pending"),
		FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder), 1);
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 10., Records);
	TestEqual(TEXT("A successful stationary-view retry clears the coordinate"),
		FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder), 0);
	TestTrue(TEXT("The recovered coordinate contains its concrete layer snapshots"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
		}));
	TestTrue(TEXT("A captured coordinate retains its deduplication hashes"),
		FNavigationInsightsTestAccess::GetTileHashCoordinateCount(Recorder) > 0);
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			TestEqual(TEXT("An uncaptured retry uses the inspection time"), Record.TimeStamp, 10.);
		}
	}

	Recorder.Reset();
	Records.Reset();
	InvalidTile->header->vertCount = 0;
	Recorder.Collect(*Fixture.NavMesh, {}, 10., Records);
	InvalidTile->header->vertCount = ValidVertexCount;
	FNavMeshDirtyDebugBox RetryRebuild;
	RetryRebuild.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	RetryRebuild.Tile = FIntPoint::ZeroValue;
	RetryRebuild.Sequence = 1;
	RetryRebuild.Time = 10.1;
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&RetryRebuild, 1), 10.1, Records);
	TestTrue(TEXT("A real rebuild retries immediately inside the failure delay"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.TimeStamp == 10.1;
		}));
	const TArray<FVector> SavedViewLocations = Fixture.World->ViewLocationsRenderedLastFrame;
	FPlatformProcess::SleepNoStats(1.01f);
	RetryRebuild.Sequence = 2;
	RetryRebuild.Time = 18.25;
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&RetryRebuild, 1), 20., Records);
	TestTrue(TEXT("Due periodic recapture cannot overwrite the authoritative rebuild time"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.TimeStamp == 18.25;
		}));
	Fixture.World->ViewLocationsRenderedLastFrame.Reset();
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 10.25, Records);
	TestEqual(TEXT("The empty collection after the last viewer leaves prunes tile hashes"),
		FNavigationInsightsTestAccess::GetTileHashCoordinateCount(Recorder), 0);
	Fixture.World->ViewLocationsRenderedLastFrame = SavedViewLocations;
	Recorder.Reset();
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 10., Records);
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		const dtMeshTile* const Tile = Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot ?
			Mesh->getTileAt(Record.Tile.X, Record.Tile.Y, Record.Tile.Z) : nullptr;
		if (Tile && Tile->header)
		{
			// Version 3 adds two header counts, the detail vertices, the per-polygon detail counts and the detail triangles.
			const dtMeshHeader& Header = *Tile->header;
			const int32 DetailBytes = 8 + Header.detailVertCount * 6 + Header.polyCount * 2 + Header.detailTriCount * 4;
			AddInfo(FString::Printf(TEXT("Tile payload v3 is %d bytes; the v2 layout is %d bytes (%d polygons, %d detail vertices, %d detail triangles)."),
				Record.Data.Num(), Record.Data.Num() - DetailBytes, Header.polyCount, Header.detailVertCount, Header.detailTriCount));
		}
	}

	FNavigationDebugRecordQueue Queue;
	Queue.SetLimits(60., 1, 1);
	int32 RejectedSnapshots = 0;
	for (FNavigationTileDebugRecord& Polygon : Records)
	{
		if (Polygon.Kind != ENavigationTileDebugRecordKind::TileSnapshot)
		{
			continue;
		}

		FNavigationDebugRecord Record;
		Record.Owner = Fixture.NavMesh;
		Record.Kind = ENavigationDebugRecordKind::Polygon;
		Record.Polygon = MoveTemp(Polygon);
		TestFalse(TEXT("The real queue byte cap rejects the polygon"), Queue.Enqueue(MoveTemp(Record), 10.));
		TestFalse(TEXT("A rejection retains the copied geometry for producer recovery"), Record.Polygon.Data.IsEmpty());
		Recorder.RejectRecord(Record.Polygon);
		++RejectedSnapshots;
	}

	TestEqual(TEXT("Both concrete layer snapshots encounter rejection"), RejectedSnapshots, 2);
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 11., Records);
	int32 RetriedSnapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++RetriedSnapshots;
			TestEqual(TEXT("Rejected baselines retry without movement or another rebuild"), Record.TimeStamp, 10.);
		}
	}

	TestEqual(TEXT("Neither rejected layer is suppressed by dedupe"), RetriedSnapshots, 2);
	Queue.Reset();
	Queue.SetLimits(60., 1, FNavigationDebugRecordQueue::MaximumBytes);
	FNavigationDebugRecord Blocker;
	Blocker.Owner = Fixture.NavMesh;
	TestTrue(TEXT("A queued control exhausts record capacity"), Queue.Enqueue(MoveTemp(Blocker), 11.));
	for (FNavigationTileDebugRecord& Polygon : Records)
	{
		if (Polygon.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			FNavigationDebugRecord Record;
			Record.Owner = Fixture.NavMesh;
			Record.Kind = ENavigationDebugRecordKind::Polygon;
			Record.Polygon = MoveTemp(Polygon);
			TestFalse(TEXT("The record capacity also rejects a retry"), Queue.Enqueue(MoveTemp(Record), 11.));
			Recorder.RejectRecord(Record.Polygon);
		}
	}

	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 11.5, Records);
	Queue.Reset();
	Queue.SetLimits(60., 16, FNavigationDebugRecordQueue::MaximumBytes);
	RetriedSnapshots = 0;
	for (FNavigationTileDebugRecord& Polygon : Records)
	{
		if (Polygon.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++RetriedSnapshots;
			FNavigationDebugRecord Record;
			Record.Owner = Fixture.NavMesh;
			Record.Kind = ENavigationDebugRecordKind::Polygon;
			Record.Polygon = MoveTemp(Polygon);
			TestTrue(TEXT("The recovered baseline is accepted by the real queue"), Queue.Enqueue(MoveTemp(Record), 11.));
		}
	}

	TestEqual(TEXT("Both capacity-rejected layers recover after capacity returns"), RetriedSnapshots, 2);
	TestTrue(TEXT("Queue acceptance leaves the snapshot hash uncommitted"),
		Queue.Peek() && Queue.Peek()->Polygon.SnapshotDelivery && !Queue.Peek()->Polygon.SnapshotDelivery->bDelivered);
	TestTrue(TEXT("Expiry inspection drops the first snapshot and withholds the expired second"), Queue.Peek(72.) == nullptr);
	TestTrue(TEXT("Expiry inspection drops the second snapshot"), Queue.Peek(72.) == nullptr);
	TestEqual(TEXT("Both accepted snapshots expire without writing"), Queue.GetDroppedRecords(nullptr), uint64(2));
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 11.75, Records);
	int32 ExpiredRetries = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind != ENavigationTileDebugRecordKind::TileSnapshot)
		{
			continue;
		}

		++ExpiredRetries;
		TestEqual(TEXT("A silently expired baseline retries at its capture time"), Record.TimeStamp, 10.);
		TestFalse(TEXT("Retry capture does not commit the deduplication hash"), Record.SnapshotDelivery->bDelivered);
		FNavigationTileDebugRecord InvalidRecord = Record;
		InvalidRecord.Data.Reset();
		WriteNavigationTileDebugRecord(*Fixture.NavMesh, InvalidRecord);
		TestFalse(TEXT("A rejected trace payload does not commit the hash"), Record.SnapshotDelivery->bDelivered);
		WriteNavigationTileDebugRecord(*Fixture.NavMesh, Record);
		TestTrue(TEXT("Writing the snapshot commits its deduplication baseline"), Record.SnapshotDelivery->bDelivered);
		TestEqual(TEXT("The committed hash matches the written payload"), Record.SnapshotDelivery->CommittedHash, Record.ContentHash);
	}

	TestEqual(TEXT("Stationary collection recovers both expired layers without rollback notification"), ExpiredRetries, 2);
	Records.Reset();
	FNavMeshDirtyDebugBox Rebuilt;
	Rebuilt.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	Rebuilt.Tile = FIntPoint::ZeroValue;
	Rebuilt.Sequence = 1;
	Rebuilt.Time = 12.;
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&Rebuilt, 1), 12., Records);
	int32 Snapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		Snapshots += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot ? 1 : 0;
	}

	TestEqual(TEXT("An unchanged rebuild refreshes both concrete layer snapshots"), Snapshots, 2);
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			TestEqual(TEXT("The unchanged snapshot is current at the rebuild time"), Record.TimeStamp, 12.);
			if (Record.Tile.Z == 0)
			{
				Recorder.RejectRecord(Record);
			}
		}
	}

	FNavigationTileDebugRecord PendingRemoval;
	if (TestTrue(TEXT("A rejected unchanged refresh retains its removal baseline"),
		Recorder.CaptureTileRemoval(FIntPoint::ZeroValue, 0, PendingRemoval)))
	{
		PendingRemoval.TimeStamp = 12.;
		Recorder.RejectRecord(PendingRemoval);
	}

	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 12.5, Records);
	Snapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++Snapshots;
			TestEqual(TEXT("A rejected unchanged refresh retries the rebuild time"), Record.TimeStamp, 12.);
		}
	}

	TestEqual(TEXT("The rejected unchanged refresh retries the complete coordinate while stationary"), Snapshots, 2);
	UE::Navigation::FNavigationInsightsTestAccess::InvalidateTileLayer(Recorder, FIntPoint::ZeroValue, 0);
	Records.Reset();
	Rebuilt.Sequence = 2;
	Rebuilt.Time = 13.;
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&Rebuilt, 1), 13., Records);
	Snapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++Snapshots;
			TestEqual(TEXT("Both layers refresh at the new rebuild time"), Record.TimeStamp, 13.);
		}
	}

	TestEqual(TEXT("A new column rebuild refreshes its invalidated and unchanged layers"), Snapshots, 2);
	const dtMeshTile* const ChangedTile = Mesh->getTileAt(0, 0, 0);
	if (!TestNotNull(TEXT("The accepted concrete layer remains available for an update"), ChangedTile))
	{
		return false;
	}

	ChangedTile->polys[0].flags = 2;
	Records.Reset();
	Rebuilt.Sequence = 3;
	Rebuilt.Time = 13.5;
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&Rebuilt, 1), 13.5, Records);
	int32 RejectedUpdates = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			Recorder.RejectRecord(Record);
			++RejectedUpdates;
		}
	}

	TestEqual(TEXT("Both changed and unchanged layer refreshes can be rejected"), RejectedUpdates, 2);
	TestFalse(TEXT("The concrete layer is removed from Detour"), dtStatusFailed(Mesh->removeTile(FirstLayer, nullptr, nullptr)));
	Records.Reset();
	Rebuilt.Sequence = 4;
	Rebuilt.Time = 14.;
	Recorder.Collect(*Fixture.NavMesh, MakeArrayView(&Rebuilt, 1), 14., Records);
	int32 RemovedLayers = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
		{
			Recorder.RejectRecord(Record);
			++RemovedLayers;
		}
	}

	TestEqual(TEXT("The disappeared layer creates a removal record"), RemovedLayers, 1);
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 15., Records);
	RemovedLayers = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
		{
			++RemovedLayers;
			TestEqual(TEXT("A rejected removal retries its original capture time"), Record.TimeStamp, 14.);
		}
	}

	TestEqual(TEXT("A rejected layer removal is retried without another rebuild"), RemovedLayers, 1);
	Window->SetWithCurrentPriority(9);
	Recorder.Reset();
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 16., Records);
	TestTrue(TEXT("A window larger than one capture pass defers coordinates"),
		FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder) >= 17);
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 17., Records);
	TestEqual(TEXT("Deferred coordinates drain without viewer movement"),
		FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder), 0);
	TArray<FNavMeshDirtyDebugBox> RebuiltBatch;
	uint64 Sequence = Rebuilt.Sequence;
	for (int32 TileY = -4; TileY <= 4; ++TileY)
	{
		for (int32 TileX = -4; TileX <= 4; ++TileX)
		{
			if (FMath::Abs(TileX) <= 1 && FMath::Abs(TileY) <= 1)
			{
				continue;
			}

			FNavMeshDirtyDebugBox& Event = RebuiltBatch.AddDefaulted_GetRef();
			Event.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
			Event.Tile = FIntPoint(TileX, TileY);
			Event.Sequence = ++Sequence;
			Event.Time = 18.;
		}
	}

	// Neighbor refreshes also enqueue the center, so place those events behind the capture allowance.
	for (int32 TileY = -1; TileY <= 1; ++TileY)
	{
		for (int32 TileX = -1; TileX <= 1; ++TileX)
		{
			if (TileX == 0 && TileY == 0)
			{
				continue;
			}

			FNavMeshDirtyDebugBox& Event = RebuiltBatch.AddDefaulted_GetRef();
			Event.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
			Event.Tile = FIntPoint(TileX, TileY);
			Event.Sequence = ++Sequence;
			Event.Time = 18.;
		}
	}

	FNavMeshDirtyDebugBox& LastRebuild = RebuiltBatch.AddDefaulted_GetRef();
	LastRebuild.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	LastRebuild.Tile = FIntPoint::ZeroValue;
	LastRebuild.Sequence = ++Sequence;
	LastRebuild.Time = 18.25;

	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, RebuiltBatch, 18.5, Records);
	TestFalse(TEXT("The later rebuilt concrete coordinate waits behind the capture bound"),
		Records.ContainsByPredicate([](const FNavigationTileDebugRecord& Record)
		{
			return Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot;
		}));
	Records.Reset();
	Recorder.Collect(*Fixture.NavMesh, {}, 19., Records);
	Snapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++Snapshots;
			TestEqual(TEXT("A deferred unchanged rebuild retains its freshness time"), Record.TimeStamp, 18.25);
		}
	}

	TestEqual(TEXT("The deferred unchanged layer refreshes on the next collection"), Snapshots, 1);

	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavigationPolygonOnlyTileRemovalTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.PolygonOnlyTileRemoval",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

void FNavigationPolygonOnlyTileRemovalTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("LayerRemoval"));
	OutTestCommands.Add(TEXT("LayerRemoval"));
	OutBeautifiedNames.Add(TEXT("BeforeMeshReset"));
	OutTestCommands.Add(TEXT("BeforeMeshReset"));
}

bool FNavigationPolygonOnlyTileRemovalTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("Active navigation collection owns recording; the isolated removal test is skipped."));

		return true;
	}

	IConsoleVariable* const Window = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles"));
	IConsoleVariable* const Dedupe = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.HashDedupe"));
	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	IConsoleVariable* const BacklogSeconds = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.BacklogSeconds"));
	if (!TestNotNull(TEXT("The tile window control exists"), Window)
		|| !TestNotNull(TEXT("The dedupe control exists"), Dedupe)
		|| !TestNotNull(TEXT("The frame allowance exists"), Allowance)
		|| !TestNotNull(TEXT("The backlog age control exists"), BacklogSeconds))
	{
		return false;
	}

	const int32 PreviousWindow = Window->GetInt();
	const int32 PreviousDedupe = Dedupe->GetInt();
	const int32 PreviousAllowance = Allowance->GetInt();
	const float PreviousBacklogSeconds = BacklogSeconds->GetFloat();
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The isolated removal world exists"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The removal fixture constructs a real Detour mesh"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	UObjectTraceWorldSubsystem* const TraceWorld = Fixture.World->GetSubsystem<UObjectTraceWorldSubsystem>();
	if (!TestNotNull(TEXT("The physical Detour mesh exists"), Mesh)
		|| !TestNotNull(TEXT("The isolated world exposes its trace clock"), TraceWorld))
	{
		return false;
	}

	dtTileRef FirstLayer = 0;
	dtTileRef SecondLayer = 0;
	if (!TestTrue(TEXT("The removed layer has actual polygons"), Private::AddTestTile(*Mesh, 0, FirstLayer))
		|| !TestTrue(TEXT("The sibling layer has actual polygons"), Private::AddTestTile(*Mesh, 1, SecondLayer)))
	{
		return false;
	}

	const FVector ViewLocation(-Mesh->m_params.orig[0] - 1., -Mesh->m_params.orig[2] - 1., Mesh->m_params.orig[1]);
	Fixture.World->ViewLocationsRenderedLastFrame = {ViewLocation};
	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	ON_SCOPE_EXIT
	{
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		PollNavigationInsightsGates();
		StopNavigationDirtyDebugRecording();
		Window->SetWithCurrentPriority(PreviousWindow);
		Dedupe->SetWithCurrentPriority(PreviousDedupe);
		Allowance->SetWithCurrentPriority(PreviousAllowance);
		BacklogSeconds->SetWithCurrentPriority(PreviousBacklogSeconds);
	};
	Window->SetWithCurrentPriority(1);
	Dedupe->SetWithCurrentPriority(1);
	Allowance->SetWithCurrentPriority(1);
	BacklogSeconds->SetWithCurrentPriority(1.f);
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	if (!TestTrue(TEXT("The polygon-only sink enables"), UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	FNavigationDirtyDebugRecorder Recorder;
	Recorder.Tick(*Fixture.NavigationSystem);
	TestEqual(TEXT("The production flush consumes its frame allowance"), FNavigationRecordingTestAccess::GetState().FrameRecords, 1);
	TestFalse(TEXT("Polygon-only recording sends no dirty baseline, so it never completes one"),
		FNavigationRecordingTestAccess::IsDirtyBaselineComplete(*Fixture.NavMesh));
	TArray<FNavigationTileDebugRecord> Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	uint64 FirstHash = 0;
	int32 Baselines = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		WriteNavigationTileDebugRecord(*Fixture.NavMesh, Record);
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++Baselines;
			if (Record.Tile.Z == 0)
			{
				FirstHash = Record.ContentHash;
			}
		}
	}

	if (!TestEqual(TEXT("Both concrete layers have accepted production baselines"), Baselines, 2))
	{
		return false;
	}

	if (Parameters == TEXT("BeforeMeshReset"))
	{
		FWorldDelegates::OnWorldTickEnd.Broadcast(Fixture.World, LEVELTICK_All, 0.1f);
		Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
		int32 GlobalBaselines = 0;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			GlobalBaselines += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot ? 1 : 0;
		}

		if (!TestEqual(TEXT("World-tick sampling gives the plugin both layer baselines"), GlobalBaselines, 2))
		{
			return false;
		}

		IConsoleVariable* const RecentDuration = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
		if (!TestNotNull(TEXT("The recent-tile duration control exists"), RecentDuration))
		{
			return false;
		}

		const float PreviousDuration = RecentDuration->GetFloat();
		RecentDuration->SetWithCurrentPriority(1.f);
		PollNavigationInsightsGates();
		ON_SCOPE_EXIT
		{
			RecentDuration->SetWithCurrentPriority(PreviousDuration);
			PollNavigationInsightsGates();
		};

		INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
		Observer.OnTileAdded(Fixture.NavMesh, FNavTileRef(FirstLayer));
		Observer.OnTileAdded(Fixture.NavMesh, FNavTileRef(SecondLayer));
		TestTrue(TEXT("The first reference is recent before reset"), IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(FirstLayer)));
		TestTrue(TEXT("The second reference is recent before reset"), IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(SecondLayer)));
		TraceWorld->ElapsedTime = 20.;
		Observer.OnBeforeNavMeshReset(Fixture.NavMesh);
		Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
		TSet<int32> RemovedLayers;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
			{
				RemovedLayers.Add(Record.Tile.Z);
				TestEqual(TEXT("Mesh-reset removals preserve tile coordinates"), FIntPoint(Record.Tile.X, Record.Tile.Y), FIntPoint::ZeroValue);
				TestEqual(TEXT("Mesh-reset removals preserve their actual capture clock"), Record.TimeStamp, 20.);
			}
		}

		TestEqual(TEXT("Mesh reset emits one removal per concrete layer"), Records.Num(), 2);
		TestTrue(TEXT("The plugin enumerates both removed layers"), RemovedLayers.Num() == 2 && RemovedLayers.Contains(0) && RemovedLayers.Contains(1));
		TestFalse(TEXT("Reset notification clears the first recent reference"), IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(FirstLayer)));
		TestFalse(TEXT("Reset notification clears the second recent reference"), IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(SecondLayer)));
		TestNotNull(TEXT("The notification runs before the first identity is discarded"), Mesh->getTileByRef(FirstLayer));
		TestNotNull(TEXT("The notification runs before the second identity is discarded"), Mesh->getTileByRef(SecondLayer));

		return !HasAnyErrors();
	}

	const uint64 BeforeUnseenRemoval = FNavigationInsightsTestAccess::GetAllocatedSize(Recorder);
	FNavigationDirtyDebugRecorder UnseenRecorder;
	UnseenRecorder.RecordTileRemoval(*Fixture.NavMesh, FIntPoint::ZeroValue, 0);
	TestEqual(TEXT("Removal never creates a missing navdata recorder"),
		FNavigationInsightsTestAccess::GetAllocatedSize(UnseenRecorder), uint64(0));
	Recorder.RecordTileRemoval(*Fixture.NavMesh, FIntPoint(17, 23), 4);
	TestEqual(TEXT("An unseen removal allocates no coordinate state"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder), BeforeUnseenRemoval);
	TestEqual(TEXT("An unseen layer queues no tombstone"), FNavigationRecordingTestAccess::GetState().QueuedRecords, 0);
	TraceWorld->ElapsedTime = 20.;
	Recorder.RecordTileRemoval(*Fixture.NavMesh, FIntPoint::ZeroValue, 0);
	TestFalse(TEXT("The accepted removal physically deletes its Detour layer"), dtStatusFailed(Mesh->removeTile(FirstLayer, nullptr, nullptr)));
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	if (!TestEqual(TEXT("Physical removal queues a binary record before collection or any rebuild"), Records.Num(), 1))
	{
		return false;
	}

	TestTrue(TEXT("The immediate binary record is TileRemoved"), Records[0].Kind == ENavigationTileDebugRecordKind::TileRemoved);
	TestEqual(TEXT("The removed record identifies only layer zero"), Records[0].Tile, FIntVector::ZeroValue);
	TestEqual(TEXT("The removal carries the accepted layer hash"), Records[0].ContentHash, FirstHash);
	TestEqual(TEXT("The removal captures the actual trace clock"), Records[0].TimeStamp, 20.);
	TestTrue(TEXT("The removed layer is physically absent"), Mesh->getTileAt(0, 0, 0) == nullptr);
	TestNotNull(TEXT("The sibling layer remains physically installed"), Mesh->getTileAt(0, 0, 1));
	Recorder.Tick(*Fixture.NavigationSystem);
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		TestTrue(TEXT("A stationary collect emits no duplicate removal or sibling snapshot"),
			Record.Kind != ENavigationTileDebugRecordKind::TileRemoved && Record.Kind != ENavigationTileDebugRecordKind::TileSnapshot);
	}

	if (!TestTrue(TEXT("The identical replacement preserves its Detour reference"),
		Private::AddTestTile(*Mesh, 0, FirstLayer, FirstLayer)))
	{
		return false;
	}

	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	Observer.OnTileQueued(Fixture.NavMesh, FIntPoint::ZeroValue);
	Observer.OnTileBuildFinished(Fixture.NavMesh, FIntPoint::ZeroValue, -1.);
	Recorder.Tick(*Fixture.NavigationSystem);
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	int32 ReplacementSnapshots = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		WriteNavigationTileDebugRecord(*Fixture.NavMesh, Record);
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot)
		{
			++ReplacementSnapshots;
			TestEqual(TEXT("Both replacement and sibling snapshots use the rebuild time"), Record.TimeStamp, 20.);
			if (Record.Tile.Z == 0)
			{
				TestEqual(TEXT("Identical content emits a replacement after accepted removal"), Record.ContentHash, FirstHash);
			}
		}
	}

	TestEqual(TEXT("The identical replacement and its sibling both refresh"), ReplacementSnapshots, 2);
	for (int32 RecordIndex = 0; RecordIndex < 64; ++RecordIndex)
	{
		FNavigationDebugRecord Blocker;
		Blocker.Owner = Fixture.NavMesh;
		TestTrue(TEXT("A real FIFO blocker occupies bounded capacity"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Blocker), FPlatformTime::Seconds()));
	}

	TraceWorld->ElapsedTime = 30.;
	Recorder.RecordTileRemoval(*Fixture.NavMesh, FIntPoint::ZeroValue, 0);
	TestEqual(TEXT("A rejected removal never bypasses the full FIFO"), FNavigationRecordingTestAccess::GetState().QueuedRecords, 64);
	TestFalse(TEXT("The rejected removal still physically deletes the Detour layer"), dtStatusFailed(Mesh->removeTile(FirstLayer, nullptr, nullptr)));
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	TestTrue(TEXT("A capacity-rejected removal has no queued binary copy"), Records.IsEmpty());
	TraceWorld->ElapsedTime = 31.;
	Recorder.Tick(*Fixture.NavigationSystem);
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	int32 RetriedRemovals = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		TestTrue(TEXT("A stationary removal retry does not republish its sibling"), Record.Kind != ENavigationTileDebugRecordKind::TileSnapshot);
		if (Record.Kind == ENavigationTileDebugRecordKind::TileRemoved)
		{
			++RetriedRemovals;
			TestEqual(TEXT("The retry keeps its original removal time rather than the collection clock"), Record.TimeStamp, 30.);
			TestEqual(TEXT("Rejection restores the original accepted hash"), Record.ContentHash, FirstHash);
			TestEqual(TEXT("The retry still identifies only the physically removed layer"), Record.Tile, FIntVector::ZeroValue);
		}
	}

	TestEqual(TEXT("A full-queue removal retries once without movement or another rebuild"), RetriedRemovals, 1);
	Recorder.Tick(*Fixture.NavigationSystem);
	Records = FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		TestTrue(TEXT("An accepted retry emits no repeated removal"), Record.Kind != ENavigationTileDebugRecordKind::TileRemoved);
	}

	TestEqual(TEXT("The viewer remains stationary throughout removal and retry"), Fixture.World->ViewLocationsRenderedLastFrame[0], ViewLocation);
	TestNotNull(TEXT("The sibling survives both physical removals"), Mesh->getTileAt(0, 0, 1));
	TestFalse(TEXT("State rows stay off during binary removal and retry"), IsNavigationEventsChannelEnabled());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPolygonOnlyRecordingStopTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.PolygonOnlyStop",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPolygonOnlyRecordingStopTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("Active navigation collection owns recording; the isolated stop test is skipped."));

		return true;
	}

	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The isolated recording world exists"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The polygon-only control has a real mesh"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	Fixture.World->ViewLocationsRenderedLastFrame = {FVector::ZeroVector};
	IConsoleVariable* const CollectionVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.DirtyStats"));
	if (!CollectionVariable)
	{
		AddInfo(TEXT("The development collection console variable is unavailable in this target."));

		return true;
	}

	const int32 PreviousCollectionValue = CollectionVariable->GetInt();
	ON_SCOPE_EXIT
	{
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		CollectionVariable->SetWithCurrentPriority(PreviousCollectionValue);
		PollNavigationInsightsGates();
	};
	CollectionVariable->SetWithCurrentPriority(1);
	PollNavigationInsightsGates();
	TestTrue(TEXT("A viewer independently requests collection"), IsNavigationInsightsActive());
	TestTrue(TEXT("The polygon channel enables"), UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true));
	FNavigationDirtyDebugRecorder Recorder;
	Recorder.Tick(*Fixture.NavigationSystem);
	const FNavigationInsightsTestStorage ActiveStorage = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("The polygon-only sink owns the recording allocation"), ActiveStorage.Recording > 0);
	TestTrue(TEXT("The polygon-only recorder stores tile and viewer state"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder) > 0);
	TestTrue(TEXT("The active recording lifetime token exists"), ActiveStorage.RecordingLifetime.IsValid());
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
	PollNavigationInsightsGates();
	Recorder.Tick(*Fixture.NavigationSystem);
	const FNavigationInsightsTestStorage StoppedStorage = GetNavigationInsightsTestStorage();
	TestTrue(TEXT("The viewer keeps collection requested after the polygon sink stops"), IsNavigationInsightsActive());
	TestEqual(TEXT("Stopping a polygon-only sink releases recording state"), StoppedStorage.Recording, uint64(0));
	TestEqual(TEXT("Stopping a polygon-only sink releases the copied backlog"), StoppedStorage.Backlog, uint64(0));
	TestFalse(TEXT("The previous recording owner is destroyed"), ActiveStorage.RecordingLifetime.IsValid());
	TestEqual(TEXT("The recorder releases all copied metadata, polygon and viewer capacity"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder), uint64(0));
	Recorder.Tick(*Fixture.NavigationSystem);
	TestEqual(TEXT("A collection-only tick does not recreate recording state"),
		GetNavigationInsightsTestStorage().Recording, uint64(0));
	Recorder.RecordTileRemoval(*Fixture.NavMesh, FIntPoint(17, 23), 4);
	TestEqual(TEXT("Late removal invalidation does not allocate an off-state recorder"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder), uint64(0));
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	Recorder.Tick(*Fixture.NavigationSystem);
	TestTrue(TEXT("Re-enabling the polygon sink allocates a fresh recording owner"),
		GetNavigationInsightsTestStorage().Recording > 0);
	TestTrue(TEXT("Re-enabling recreates the polygon baseline"),
		FNavigationInsightsTestAccess::GetAllocatedSize(Recorder) > 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationInfoGridUpdatesTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.InfoGridUpdates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationInfoGridUpdatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active recording owns the queue; the isolated grid update test is skipped."));

		return true;
	}

	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	if (!TestNotNull(TEXT("The recording allowance exists"), Allowance))
	{
		return false;
	}

	const int32 PreviousAllowance = Allowance->GetInt();
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("An isolated metadata world exists"), Fixture.Initialize()))
	{
		return false;
	}

	FNavMeshDirtyDebugInfo Info = GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh);
	TestFalse(TEXT("An unavailable Detour mesh has no grid metadata"), Info.bHasRecastGrid);
	TestEqual(TEXT("Unavailable grid metadata preserves the actor tile-size display"),
		Info.TileSize, static_cast<double>(Fixture.NavMesh->GetTileSizeUU()));
	const bool bWasEventsTraceEnabled = IsNavigationEventsChannelEnabled();
	const bool bWasTileTraceEnabled = IsNavigationTileDebugEnabled();
	const bool bWasCollectionActive = IsNavigationInsightsActive();
	const bool bWasCollectionRequested = IsNavigationInsightsCollectionRequested();
	INavigationDebugObserver* const PreviousObserver = GetNavigationDebugObserver();
	bool bStateRestored = false;
	const auto RestoreFixtureState = [this, &bStateRestored, Allowance, PreviousAllowance,
		bWasEventsTraceEnabled, bWasTileTraceEnabled, bWasCollectionActive, bWasCollectionRequested, PreviousObserver]()
	{
		if (bStateRestored)
		{
			return;
		}
		bStateRestored = true;
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bWasTileTraceEnabled);
		ToggleNavigationEventsChannel(bWasEventsTraceEnabled);
		Allowance->SetWithCurrentPriority(PreviousAllowance);
		PollNavigationInsightsGates();
		TestEqual(TEXT("Cleanup restores the NavigationEvents channel"),
			IsNavigationEventsChannelEnabled(), bWasEventsTraceEnabled);
		TestEqual(TEXT("Cleanup restores the NavigationTiles channel"),
			IsNavigationTileDebugEnabled(), bWasTileTraceEnabled);
		TestEqual(TEXT("Cleanup restores collection demand"),
			IsNavigationInsightsCollectionRequested(), bWasCollectionRequested);
		TestEqual(TEXT("Cleanup restores collection activity"), IsNavigationInsightsActive(), bWasCollectionActive);
		TestTrue(TEXT("Cleanup restores the published observer"), GetNavigationDebugObserver() == PreviousObserver);
		TestEqual(TEXT("Cleanup restores the recording allowance"), Allowance->GetInt(), PreviousAllowance);
		TestEqual(TEXT("Cleanup releases fixture recording storage"),
			GetNavigationInsightsTestStorage().GetObservedBytes(), uint64(0));
	};
	ON_SCOPE_EXIT
	{
		RestoreFixtureState();
	};
	Allowance->SetWithCurrentPriority(1);
	if (!TestTrue(TEXT("State rows enable through their real channel"),
		UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true)))
	{
		return false;
	}

	PollNavigationInsightsGates();
	FNavigationDirtyDebugRecorder Recorder;
	Recorder.Tick(*Fixture.NavigationSystem);
	const auto ReadInfoRows = []()
	{
		TArray<FString> InfoRows;
		for (const FString& Text : FNavigationRecordingTestAccess::GetQueuedTexts())
		{
			if (Text.StartsWith(TEXT("Info:")))
			{
				InfoRows.Add(Text);
			}
		}

		return InfoRows;
	};
	const auto LastInfoRow = [](const TArray<FString>& Rows)
	{
		return Rows.IsEmpty() ? FString() : Rows.Last();
	};
	TArray<FString> InfoRows = ReadInfoRows();
	if (!TestEqual(TEXT("Recording first emits Info before the grid exists"), InfoRows.Num(), 1))
	{
		return false;
	}

	TestFalse(TEXT("The unavailable Info row omits every origin field"), InfoRows.Last().Contains(TEXT("recast_origin_")));
	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("A Detour grid becomes available during recording"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("The actual mesh supplies grid parameters"), Mesh))
	{
		return false;
	}

	const dtNavMeshParams OriginalParams = Mesh->m_params;
	ON_SCOPE_EXIT
	{
		Mesh->m_params = OriginalParams;
	};
	Info = GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh);
	TestTrue(TEXT("A finite square Detour grid is available"), Info.bHasRecastGrid);
	TestTrue(TEXT("The control uses a nonzero Recast origin"),
		OriginalParams.orig[0] != 0. && OriginalParams.orig[1] != 0. && OriginalParams.orig[2] != 0.);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		TestEqual(TEXT("Origin components retain the actual Recast axes without conversion"),
			Info.RecastOrigin[Axis], static_cast<double>(OriginalParams.orig[Axis]));
	}

	Recorder.Tick(*Fixture.NavigationSystem);
	InfoRows = ReadInfoRows();
	TestEqual(TEXT("Late grid availability emits new Info without a settings change"), InfoRows.Num(), 2);
	Mesh->m_params.tileWidth = static_cast<dtReal>(50.123456789012345);
	Mesh->m_params.tileHeight = Mesh->m_params.tileWidth;
	Mesh->m_params.orig[0] = static_cast<dtReal>(100.12345678901234);
	Mesh->m_params.orig[1] = static_cast<dtReal>(30.23456789012345);
	Mesh->m_params.orig[2] = static_cast<dtReal>(-200.34567890123456);
	Recorder.Tick(*Fixture.NavigationSystem);
	InfoRows = ReadInfoRows();
	if (!TestEqual(TEXT("Changing the actual grid emits another Info row"), InfoRows.Num(), 3))
	{
		return false;
	}

	const FString ChangedInfo = InfoRows.Last();
	const TCHAR* const Fields[] = {TEXT("tile_size="), TEXT("recast_origin_x="),
		TEXT("recast_origin_y="), TEXT("recast_origin_z=")};
	const double Expected[] = {static_cast<double>(Mesh->m_params.tileWidth),
		static_cast<double>(Mesh->m_params.orig[0]), static_cast<double>(Mesh->m_params.orig[1]),
		static_cast<double>(Mesh->m_params.orig[2])};
	for (int32 FieldIndex = 0; FieldIndex < UE_ARRAY_COUNT(Fields); ++FieldIndex)
	{
		double Parsed = 0.;
		TestTrue(TEXT("Every complete grid field is numeric"), FParse::Value(*ChangedInfo, Fields[FieldIndex], Parsed));
		TestEqual(TEXT("Grid serialization round-trips the actual parameter exactly"), Parsed, Expected[FieldIndex], 0.);
	}

	TestTrue(TEXT("The current mesh width differs from mutable actor settings"),
		Expected[0] != static_cast<double>(Fixture.NavMesh->GetTileSizeUU()));
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Mesh->m_params.orig[Axis] += static_cast<dtReal>(0.125000123456);
		Recorder.Tick(*Fixture.NavigationSystem);
		InfoRows = ReadInfoRows();
		TestEqual(TEXT("Changing an origin component alone emits Info"), InfoRows.Num(), 4 + Axis);
		double Parsed = 0.;
		TestTrue(TEXT("The changed origin remains numeric"),
			FParse::Value(*LastInfoRow(InfoRows), Fields[Axis + 1], Parsed));
		TestEqual(TEXT("An origin-only update retains exact parameter precision"),
			Parsed, static_cast<double>(Mesh->m_params.orig[Axis]), 0.);
	}

	Mesh->m_params.tileWidth += 0.25;
	Mesh->m_params.tileHeight = Mesh->m_params.tileWidth;
	Recorder.Tick(*Fixture.NavigationSystem);
	TestEqual(TEXT("Changing only the square grid size emits Info"), ReadInfoRows().Num(), 7);
	Recorder.Tick(*Fixture.NavigationSystem);
	TestEqual(TEXT("An unchanged available grid does not repeat Info"), ReadInfoRows().Num(), 7);
	Mesh->m_params.tileHeight = Mesh->m_params.tileWidth + 1.;
	Recorder.Tick(*Fixture.NavigationSystem);
	InfoRows = ReadInfoRows();
	TestEqual(TEXT("Losing a square grid emits replacement Info"), InfoRows.Num(), 8);
	TestFalse(TEXT("A nonsquare grid omits all origin fields"), LastInfoRow(InfoRows).Contains(TEXT("recast_origin_")));
	Info = GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh);
	TestFalse(TEXT("A nonsquare grid is unavailable"), Info.bHasRecastGrid);
	TestEqual(TEXT("Invalid parameters preserve the existing tile-size display"),
		Info.TileSize, static_cast<double>(Fixture.NavMesh->GetTileSizeUU()));
	Mesh->m_params = OriginalParams;
	const dtReal InvalidOrigins[] = {std::numeric_limits<dtReal>::infinity(),
		std::numeric_limits<dtReal>::quiet_NaN()};
	for (const dtReal InvalidOrigin : InvalidOrigins)
	{
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Mesh->m_params.orig[Axis] = InvalidOrigin;
			TestFalse(TEXT("Every nonfinite origin component independently invalidates the grid"),
				GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh).bHasRecastGrid);
			Mesh->m_params.orig[Axis] = OriginalParams.orig[Axis];
		}
	}

	const dtReal InvalidSizes[] = {0., -1., std::numeric_limits<dtReal>::infinity(),
		std::numeric_limits<dtReal>::quiet_NaN()};
	for (const dtReal InvalidSize : InvalidSizes)
	{
		Mesh->m_params.tileWidth = InvalidSize;
		Mesh->m_params.tileHeight = InvalidSize;
		TestFalse(TEXT("Zero, negative and nonfinite sizes cannot describe a grid"),
			GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh).bHasRecastGrid);
	}

	Mesh->m_params = OriginalParams;
	for (dtReal& Origin : Mesh->m_params.orig)
	{
		Origin = 0.;
	}

	Recorder.Tick(*Fixture.NavigationSystem);
	InfoRows = ReadInfoRows();
	TestEqual(TEXT("Restoring a square grid emits Info even with zero origin"), InfoRows.Num(), 9);
	TestTrue(TEXT("Zero origin is a complete valid grid"), GatherNavMeshDirtyDebugInfo(*Fixture.NavMesh).bHasRecastGrid);
	TestTrue(TEXT("A zero origin is serialized explicitly"), LastInfoRow(InfoRows).Contains(TEXT("recast_origin_x=0 ")));
	dtTileRef SampledTile = 0;
	TestTrue(TEXT("The metadata fixture acquires a concrete tile"), Private::AddTestTile(*Mesh, 0, SampledTile));
	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	InfoRows = ReadInfoRows();
	TestEqual(TEXT("The normal sample cadence refreshes changing tile counts"), InfoRows.Num(), 10);
	TestTrue(TEXT("The replacement Info contains the active concrete tile"), LastInfoRow(InfoRows).Contains(TEXT("active_tiles=1 ")));
	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	TestEqual(TEXT("Unchanged sampled metadata does not emit another Info row"), ReadInfoRows().Num(), 10);
	RestoreFixtureState();

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationTileBurstCoalescingTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.TileBurstCoalescing",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationTileBurstCoalescingTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("Active navigation collection owns recording; the isolated burst test is skipped."));

		return true;
	}

	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	IConsoleVariable* const BacklogSeconds = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.BacklogSeconds"));
	IConsoleVariable* const Baseline = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.Baseline"));
	if (!TestNotNull(TEXT("The frame allowance exists"), Allowance)
		|| !TestNotNull(TEXT("The backlog age control exists"), BacklogSeconds)
		|| !TestNotNull(TEXT("The baseline control exists"), Baseline))
	{
		return false;
	}

	const int32 PreviousAllowance = Allowance->GetInt();
	const float PreviousBacklogSeconds = BacklogSeconds->GetFloat();
	const int32 PreviousBaseline = Baseline->GetInt();
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The isolated burst world exists"), Fixture.Initialize()))
	{
		return false;
	}

	// Like a navmesh that failed registration, it receives tile events but never joins the navigation system.
	ARecastNavMesh* const Leftover = Fixture.World->SpawnActor<ARecastNavMesh>();
	if (!TestNotNull(TEXT("The unregistered navmesh exists"), Leftover))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
		StopNavigationDirtyDebugRecording();
		Allowance->SetWithCurrentPriority(PreviousAllowance);
		BacklogSeconds->SetWithCurrentPriority(PreviousBacklogSeconds);
		Baseline->SetWithCurrentPriority(PreviousBaseline);
	};
	// One record per frame and one second of age give the smallest FIFO, 64 records.
	constexpr int32 Capacity = 64;
	Allowance->SetWithCurrentPriority(1);
	BacklogSeconds->SetWithCurrentPriority(1.f);
	if (!TestTrue(TEXT("State rows enable through their real channel"),
		UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true)))
	{
		return false;
	}

	PollNavigationInsightsGates();
	const uint64 PreviousFrame = GFrameCounter;
	ON_SCOPE_EXIT
	{
		GFrameCounter = PreviousFrame;
	};
	FNavigationDirtyDebugRecorder Recorder;

	const auto TickFrame = [&Recorder, &Fixture]()
	{
		++GFrameCounter;
		Recorder.Tick(*Fixture.NavigationSystem);
	};
	TickFrame();
	for (int32 Frame = 0; Frame < 4 * Capacity && FNavigationRecordingTestAccess::GetState().QueuedRecords > 0; ++Frame)
	{
		TickFrame();
	}

	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	const uint64 IdleBytes = GetNavigationInsightsTestStorage().Recording;
	constexpr int32 TileCount = 300;
	uint64 Sequence = 1;
	const auto Burst = [&Fixture, Leftover, &Sequence](double BuildMilliseconds)
	{
		const ENavMeshDirtyDebugBoxKind Kinds[] = {ENavMeshDirtyDebugBoxKind::QueuedTile,
			ENavMeshDirtyDebugBoxKind::RunningTile, ENavMeshDirtyDebugBoxKind::RebuiltTile};
		for (int32 Index = 0; Index < TileCount; ++Index)
		{
			FNavMeshDirtyDebugBox Event;
			Event.Tile = FIntPoint(Index % 20, Index / 20);
			Event.Bounds = FBox(FVector(Event.Tile.X * 100., Event.Tile.Y * 100., 0.),
				FVector(Event.Tile.X * 100. + 100., Event.Tile.Y * 100. + 100., 0.));
			for (const ENavMeshDirtyDebugBoxKind Kind : Kinds)
			{
				const bool bRebuilt = Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile;
				Event.Kind = Kind;
				Event.BuildMilliseconds = bRebuilt ? BuildMilliseconds : -1.;
				Event.Sequence = bRebuilt ? Sequence++ : 0;
				RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, Event);
				RecordNavMeshDirtyDebugEvent(*Leftover, Event);
			}
		}
	};
	Burst(1.);
	FNavigationRecordingTestState State = FNavigationRecordingTestAccess::GetState();
	TestTrue(TEXT("The burst is well above the FIFO capacity"), TileCount * 3 > Capacity * 10);
	TestEqual(TEXT("A burst keeps one entry per navmesh and tile"), State.PendingTiles, TileCount * 2);
	TestEqual(TEXT("Tile events never enter the bounded FIFO"), State.QueuedRecords, 0);
	TestEqual(TEXT("A burst drops no state row"), State.ResendOwners, 0);
	const uint64 BurstBytes = GetNavigationInsightsTestStorage().Recording;
	Burst(2.);
	TestEqual(TEXT("A repeated burst over the same tiles adds no entry"),
		FNavigationRecordingTestAccess::GetState().PendingTiles, TileCount * 2);
	TestEqual(TEXT("A repeated burst over the same tiles allocates no memory"),
		GetNavigationInsightsTestStorage().Recording, BurstBytes);
	const TArray<FString> Texts = FNavigationRecordingTestAccess::GetPendingTileTexts();
	TestEqual(TEXT("Each coalesced tile writes one row"), Texts.Num(), TileCount * 2);
	int32 FinalRows = 0;
	for (const FString& Text : Texts)
	{
		FinalRows += Text.Contains(TEXT("state=Rebuilt")) && Text.Contains(TEXT("build_ms=2.000")) ? 1 : 0;
	}

	TestEqual(TEXT("Only the final state of every tile remains"), FinalRows, TileCount * 2);
	TickFrame();
	State = FNavigationRecordingTestAccess::GetState();
	TestTrue(TEXT("Tile preparation has its own one-tile frame allowance"), State.PreparedTiles <= 1);
	TestTrue(TEXT("A navmesh outside the navigation system is never recorded"),
		State.PendingTiles <= TileCount && State.PendingTiles >= TileCount - 2);
	int32 OverBudgetFrames = 0;
	for (int32 Frame = 0; Frame < 4 * TileCount && (State.PendingTiles > 0 || State.QueuedRecords > 0); ++Frame)
	{
		TickFrame();
		State = FNavigationRecordingTestAccess::GetState();
		OverBudgetFrames += State.FrameRecords > 1 ? 1 : 0;
	}

	TestEqual(TEXT("Writes stay within the shared frame allowance"), OverBudgetFrames, 0);
	TestEqual(TEXT("Every tile row is written"), State.PendingTiles, 0);
	TestEqual(TEXT("Draining drops no state row"), State.ResendOwners, 0);
	const uint64 DrainedBytes = GetNavigationInsightsTestStorage().Recording;
	TestTrue(TEXT("Draining releases the per-tile storage"),
		DrainedBytes <= IdleBytes || DrainedBytes - IdleBytes < (BurstBytes - IdleBytes) / 100);
	FNavMeshDirtyDebugBox PressuredTile;
	PressuredTile.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	PressuredTile.Tile = FIntPoint(200, 200);
	PressuredTile.Sequence = Sequence++;
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, PressuredTile);
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		FNavigationDebugRecord Pressure;
		Pressure.Owner = Fixture.NavMesh;
		Pressure.Text = TEXT("Recording pressure control");
		TestTrue(TEXT("The sustained text producer joins the FIFO"), FNavigationRecordingTestAccess::Enqueue(MoveTemp(Pressure), FPlatformTime::Seconds()));
		TickFrame();
		TestTrue(TEXT("FIFO promotion preserves the write allowance"), FNavigationRecordingTestAccess::GetState().FrameRecords <= 1);
	}
	TestEqual(TEXT("Sustained text cannot starve pending tile promotion"), FNavigationRecordingTestAccess::GetState().PendingTiles, 0);

	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	Baseline->SetWithCurrentPriority(0);
	INavigationDebugObserver& RecoveryObserver = GetNavigationInsightsObserver();
	const FIntPoint RecoveryQueuedTile(101, 102);
	const FIntPoint RecoveryRunningTile(103, 104);
	FNavigationInsightsTestAccess::SeedBaselineTile(*Fixture.NavMesh, RecoveryQueuedTile, ENavigationDebugTileState::Queued);
	FNavigationInsightsTestAccess::SeedBaselineTile(*Fixture.NavMesh, RecoveryRunningTile, ENavigationDebugTileState::Running);
	TestTrue(TEXT("The recovery control has no pending tile rows before the overflow"),
		FNavigationRecordingTestAccess::GetPendingTileTexts().IsEmpty());
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		FNavigationDebugRecord Blocker;
		Blocker.Owner = Fixture.NavMesh;
		Blocker.Kind = ENavigationDebugRecordKind::Polygon;
		Blocker.Polygon.Kind = ENavigationTileDebugRecordKind::TileSnapshot;
		TestTrue(TEXT("A real FIFO polygon blocker occupies bounded capacity"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Blocker), FPlatformTime::Seconds()));
	}

	TestTrue(TEXT("A full FIFO keeps a state row by evicting the oldest polygon"),
		QueueNavMeshDirtyDebugText(*Fixture.NavMesh, TEXT("Frame: pending=0 running=0 completed=0 build_ms=0.000")));
	TestEqual(TEXT("Non-polygon text never drops or triggers a resend"), FNavigationRecordingTestAccess::GetState().ResendOwners, 0);
	TestTrue(TEXT("The evicted polygon is tracked for recorder tile rollback"),
		FNavigationRecordingTestAccess::GetState().ExpiredPolygons >= 1);
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	RecoveryObserver.OnTileBuildCancelled(Fixture.NavMesh, RecoveryQueuedTile, ENavigationDebugTileState::Queued);
	RecoveryObserver.OnTileBuildCancelled(Fixture.NavMesh, RecoveryRunningTile, ENavigationDebugTileState::Running);
	for (int32 Frame = 0; Frame < 4 * Capacity && FNavigationRecordingTestAccess::GetState().PendingTiles > 0; ++Frame)
	{
		TickFrame();
	}

	TestEqual(TEXT("Recovery rows drain before the layered burst"), FNavigationRecordingTestAccess::GetState().PendingTiles, 0);
	Baseline->SetWithCurrentPriority(PreviousBaseline);

	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The layered burst has a real Detour mesh"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("The layered burst exposes its Detour mesh"), Mesh))
	{
		return false;
	}

	dtTileRef FirstLayer = 0;
	dtTileRef SecondLayer = 0;
	if (!TestTrue(TEXT("The first burst layer is installed"), Private::AddTestTile(*Mesh, 0, FirstLayer))
		|| !TestTrue(TEXT("The second burst layer is installed"), Private::AddTestTile(*Mesh, 1, SecondLayer)))
	{
		return false;
	}

	TickFrame();
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	FNavMeshDirtyDebugBox LayeredEvent;
	LayeredEvent.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	LayeredEvent.Tile = FIntPoint::ZeroValue;
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, LayeredEvent);
	LayeredEvent.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, LayeredEvent);
	LayeredEvent.Kind = ENavMeshDirtyDebugBoxKind::RunningTile;
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, LayeredEvent);
	const TArray<FString> LayeredRows = FNavigationRecordingTestAccess::GetPendingTileTexts();
	if (!TestEqual(TEXT("One coordinate retains completion, the same-frame requeue and latest state for both layers"),
		LayeredRows.Num(), 7))
	{
		return false;
	}
	TestTrue(TEXT("A completion superseded before draining still removes the placeholder"),
		LayeredRows[0].Contains(TEXT("layer=-1 state=Removed")));
	TestTrue(TEXT("A later build preserves completion evidence before draining"),
		LayeredRows[1].Contains(TEXT("state=Rebuilt")) && LayeredRows[2].Contains(TEXT("state=Rebuilt")));
	TestTrue(TEXT("A rebuild whose frame queued the tile again carries the requeue itself"),
		LayeredRows[1].EndsWith(TEXT(" requeued=1")) && LayeredRows[2].EndsWith(TEXT(" requeued=1")));
	TestFalse(TEXT("Only Rebuilt rows carry the requeue field"), LayeredRows[3].Contains(TEXT("requeued=")));
	TestTrue(TEXT("A requeue in the rebuild's frame survives the later running state"),
		LayeredRows[3].Contains(TEXT("state=Queued")) && LayeredRows[4].Contains(TEXT("state=Queued")));
	TestTrue(TEXT("The latest running state reaches both concrete layers"),
		LayeredRows[5].Contains(TEXT("state=Running")) && LayeredRows[6].Contains(TEXT("state=Running")));

	TickFrame();
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("A layered tile never exceeds the frame allowance"), State.FrameRecords, 1);
	TestEqual(TEXT("The generated tile is no longer pending"), State.PendingTiles, 0);
	TestEqual(TEXT("Concrete layers wait after placeholder removal in original order"),
		FNavigationRecordingTestAccess::GetQueuedTexts(),
		TArray<FString>({LayeredRows[1], LayeredRows[2], LayeredRows[3], LayeredRows[4], LayeredRows[5], LayeredRows[6]}));
	TickFrame();
	TestEqual(TEXT("One concrete row drains per frame"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, 5);
	for (int32 Frame = 0; Frame < 5; ++Frame)
	{
		TickFrame();
	}
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("The deferred layer uses the next frame's allowance"), State.FrameRecords, 1);
	TestEqual(TEXT("The layered batch drains without starvation"), State.QueuedRecords, 0);
	TestEqual(TEXT("Splitting layers within FIFO capacity drops no row"), State.ResendOwners, 0);

	// The debugger completes dirty requests from Rebuilt rows, so a removal after the build cannot hide the build.
	const FIntPoint EmptiedTile(40, 40);
	FNavMeshDirtyDebugBox EmptiedEvent;
	EmptiedEvent.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
	EmptiedEvent.Tile = EmptiedTile;
	EmptiedEvent.BuildMilliseconds = 2.;
	// A captured build time strictly before the world time the removals are stamped with (non-negative so WorldTimeStamp >= 0 holds).
	if (UObjectTraceWorldSubsystem* const TraceWorld = Fixture.World->GetSubsystem<UObjectTraceWorldSubsystem>())
	{
		TraceWorld->ElapsedTime = FMath::Max(TraceWorld->ElapsedTime, 2.);
	}
	const double EmptiedBuildTime = FObjectTrace::GetObjectWorldElapsedTime(Fixture.NavMesh) - 1.;
	EmptiedEvent.WorldTimeStamp = EmptiedBuildTime;
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, EmptiedEvent);
	RecordNavMeshDirtyDebugTileRemoval(*Fixture.NavMesh, EmptiedTile, 0);
	const TArray<FString> EmptiedRows = FNavigationRecordingTestAccess::GetPendingTileTexts();
	const TArray<double> EmptiedTimes = FNavigationRecordingTestAccess::GetPendingTileRecordTimeStamps();
	if (TestEqual(TEXT("A build emptied by a later removal writes its completion, a layerless removal and the removal"),
		EmptiedRows.Num(), 3) && TestEqual(TEXT("Each emptied build row has a time stamp"), EmptiedTimes.Num(), 3))
	{
		TestEqual(TEXT("The emptied build keeps its captured time"), EmptiedTimes[0], EmptiedBuildTime);
		TestTrue(TEXT("The layerless removal is stamped at the removal, after the build"),
			EmptiedTimes[1] > EmptiedBuildTime && EmptiedTimes[1] == EmptiedTimes[2]);
		TestTrue(TEXT("The emptied build still writes its Rebuilt row"),
			EmptiedRows[0].StartsWith(TEXT("Tiles: x=40 y=40 layer=-1 state=Rebuilt")) && EmptiedRows[0].Contains(TEXT("build_ms=2.000")));
		TestTrue(TEXT("A rebuild with no requeue in its frame says so"), EmptiedRows[0].EndsWith(TEXT(" requeued=0")));
		TestTrue(TEXT("A layerless removal follows so the empty column does not show as rebuilt"),
			EmptiedRows[1].StartsWith(TEXT("Tiles: x=40 y=40 layer=-1 state=Removed")));
		TestTrue(TEXT("The later layer removal keeps its order"), EmptiedRows[2].StartsWith(TEXT("Tiles: x=40 y=40 layer=0 state=Removed")));
	}
	for (int32 Frame = 0; Frame < 8 && (FNavigationRecordingTestAccess::GetState().PendingTiles > 0
		|| FNavigationRecordingTestAccess::GetState().QueuedRecords > 0); ++Frame)
	{
		TickFrame();
	}
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("The emptied build rows drain"), State.PendingTiles + State.QueuedRecords, 0);

	for (int32 RecordIndex = 0; RecordIndex < Capacity; ++RecordIndex)
	{
		FNavigationDebugRecord Blocker;
		Blocker.Owner = Fixture.NavMesh;
		Blocker.Kind = ENavigationDebugRecordKind::Histogram;
		TestTrue(TEXT("The sample rejection control fills the FIFO"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Blocker), FPlatformTime::Seconds()));
	}

	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	FNavigationDebugRecord AcceptedSample;
	if (TestTrue(TEXT("The recovered sample enters the FIFO"),
		FNavigationInsightsTestAccess::DequeueRecordingRecord(AcceptedSample)))
	{
		TestTrue(TEXT("The recovered record is a histogram"), AcceptedSample.Kind == ENavigationDebugRecordKind::Histogram);
	}

	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	const TWeakPtr<uint8> RecordingBeforeResend = GetNavigationInsightsTestStorage().RecordingLifetime;
	const int32 QueuedBeforeResend = FNavigationRecordingTestAccess::GetState().QueuedRecords;
	RequestNavigationDirtyDebugResend();
	PollNavigationDirtyDebugRecording();
	TestTrue(TEXT("A baseline resend preserves the current recording allocation"), RecordingBeforeResend.IsValid());
	TestEqual(TEXT("A baseline resend preserves undelivered histogram records"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, QueuedBeforeResend);
	FNavigationDebugRecord RecoverableSample;
	if (TestTrue(TEXT("The next histogram sample remains available after resend"),
		FNavigationInsightsTestAccess::DequeueRecordingRecord(RecoverableSample)))
	{
		TestTrue(TEXT("The retained record is a histogram"), RecoverableSample.Kind == ENavigationDebugRecordKind::Histogram);
	}

	FNavigationInsightsTestAccess::RequestSample(Recorder, *Fixture.NavMesh);
	Recorder.Tick(*Fixture.NavigationSystem);
	const TWeakPtr<uint8> PreviousTraceRecording = GetNavigationInsightsTestStorage().RecordingLifetime;
	TestTrue(TEXT("The prior trace has an undelivered sample"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords > 0);
	RequestNavigationDirtyDebugResend(true);
	PollNavigationDirtyDebugRecording();
	TestFalse(TEXT("A new trace releases the preceding recording allocation"), PreviousTraceRecording.IsValid());
	TestEqual(TEXT("A new trace does not inherit pending records"),
		FNavigationRecordingTestAccess::GetState().QueuedRecords, 0);

	INavigationDebugObserver& Observer = GetNavigationInsightsObserver();
	Observer.OnNavDataRegistered(Fixture.NavMesh);
	IConsoleVariable* const RecentDuration = IConsoleManager::Get().FindConsoleVariable(
		TEXT("ai.nav.RecentlyBuildTileDisplayTime"));
	if (!TestNotNull(TEXT("The recent-reference duration control exists"), RecentDuration))
	{
		return false;
	}

	const float PreviousRecentDuration = RecentDuration->GetFloat();
	ON_SCOPE_EXIT
	{
		RecentDuration->SetWithCurrentPriority(PreviousRecentDuration);
	};
	RecentDuration->SetWithCurrentPriority(10.f);
	PollNavigationInsightsGates();
	const FIntPoint PendingTile(7, 8);
	const FIntPoint RunningTile(9, 10);
	Observer.OnTileQueued(Fixture.NavMesh, PendingTile);
	Observer.OnTileQueued(Fixture.NavMesh, RunningTile);
	Observer.OnTileBuildStarted(Fixture.NavMesh, RunningTile);
	Observer.OnTileAdded(Fixture.NavMesh, FNavTileRef(FirstLayer));
	TestTrue(TEXT("The removed layer starts with a recent build reference"),
		IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(FirstLayer)));
	Fixture.NavMesh->MarkRequiresInitialRebuild();
	Generator.OnNavigationBoundsChanged();
	TestTrue(TEXT("The bounds-change control actually removes the concrete layer"),
		Mesh->getTileAt(0, 0, 0) == nullptr);
	const FNavMeshDirtyStatsSnapshot AfterBounds = GetNavMeshDirtyStatsSnapshot(*Fixture.NavMesh, FPlatformTime::Seconds());
	TestEqual(TEXT("Clearing bounds preserves retained queued work"), AfterBounds.PendingTiles, 1);
	TestEqual(TEXT("Clearing bounds preserves retained running work"), AfterBounds.RunningTiles, 1);
	TestFalse(TEXT("Removing geometry invalidates its recent reference without resetting work"),
		IsNavigationInsightsTileRecentlyBuilt(*Fixture.NavMesh, static_cast<uint64>(FirstLayer)));
	Observer.OnTileBuildFinished(Fixture.NavMesh, RunningTile, -1.);
	bool bFoundRetainedCompletion = false;
	for (const FNavMeshDirtyDebugBox& Box : GetNavMeshDirtyDebugSnapshot(*Fixture.NavMesh, FPlatformTime::Seconds()).Boxes)
	{
		if (Box.Kind == ENavMeshDirtyDebugBoxKind::RebuiltTile && Box.Tile == RunningTile)
		{
			bFoundRetainedCompletion = true;
			TestTrue(TEXT("A retained build preserves known timing across the bounds change"), Box.BuildMilliseconds >= 0.);
			TestTrue(TEXT("A retained build preserves known queue timing"), Box.WaitMilliseconds >= 0.);
		}
	}

	TestTrue(TEXT("The retained build records its completion"), bFoundRetainedCompletion);
	Observer.OnTileBuildCancelled(Fixture.NavMesh, PendingTile, ENavigationDebugTileState::Queued);
	for (int32 Frame = 0; Frame < 4 * Capacity; ++Frame)
	{
		State = FNavigationRecordingTestAccess::GetState();
		if (State.PendingTiles == 0 && State.QueuedRecords == 0)
		{
			break;
		}

		TickFrame();
	}

	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("The bounds-change assertions leave no queued records"), State.QueuedRecords, 0);
	TestEqual(TEXT("The bounds-change assertions leave no pending tile records"), State.PendingTiles, 0);
	{
		Private::FRecordingTestWorld SecondFixture;
		if (!TestTrue(TEXT("The fairness control creates another registered navmesh"), SecondFixture.Initialize()))
		{
			return false;
		}

		++GFrameCounter;
		FNavigationDirtyDebugRecorder SecondRecorder;
		SecondRecorder.Tick(*SecondFixture.NavigationSystem);
		FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
		for (int32 Frame = 0; Frame < 4 * Capacity && FNavigationRecordingTestAccess::GetState().PendingTiles > 0; ++Frame)
		{
			TickFrame();
		}

		FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
		for (int32 Column = 0; Column < 100; ++Column)
		{
			FNavMeshDirtyDebugBox Event;
			Event.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
			Event.Tile = FIntPoint(1000 + Column, 1000);
			RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, Event);
		}

		const bool bPreviousPolygonChannel = IsNavigationTileDebugEnabled();
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
		PollNavigationInsightsGates();
		FNavMeshDirtyDebugBox OtherOwnerEvent;
		OtherOwnerEvent.Kind = ENavMeshDirtyDebugBoxKind::RebuiltTile;
		OtherOwnerEvent.Tile = FIntPoint(2000, 2000);
		OtherOwnerEvent.Sequence = Sequence++;
		OtherOwnerEvent.WorldTimeStamp = 18.25;
		RecordNavMeshDirtyDebugEvent(*SecondFixture.NavMesh, OtherOwnerEvent);
		for (int32 RecordIndex = 0; RecordIndex < Capacity; ++RecordIndex)
		{
			FNavigationDebugRecord Pressure;
			Pressure.Owner = Fixture.NavMesh;
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(Pressure), FPlatformTime::Seconds());
		}

		for (int32 Frame = 0; Frame < 4; ++Frame)
		{
			TickFrame();
			TestTrue(TEXT("A blocked FIFO cannot bypass the preparation allowance"),
				FNavigationRecordingTestAccess::GetState().PreparedTiles <= 1);
		}

		TestEqual(TEXT("A later owner makes progress before the first owner's burst drains"),
			FNavigationRecordingTestAccess::GetPendingTileCount(*SecondFixture.NavMesh), 0);
		const TArray<FNavMeshDirtyDebugBox> Completions =
			FNavigationRecordingTestAccess::GetPolygonCompletions(*SecondFixture.NavMesh);
		TestTrue(TEXT("Global row preparation retains another world's original polygon completion"),
			Completions.ContainsByPredicate([OtherOwnerEvent](const FNavMeshDirtyDebugBox& Completion)
			{
				return Completion.Tile == OtherOwnerEvent.Tile && Completion.Sequence == OtherOwnerEvent.Sequence
					&& Completion.Time == 18.25;
			}));
		TestTrue(TEXT("The first owner still has substantial pending work"),
			FNavigationRecordingTestAccess::GetPendingTileCount(*Fixture.NavMesh) > 90);
		++GFrameCounter;
		SecondRecorder.Tick(*SecondFixture.NavigationSystem);
		TestTrue(TEXT("The owning world's collector consumes its retained completions"),
			FNavigationRecordingTestAccess::GetPolygonCompletions(*SecondFixture.NavMesh).IsEmpty());
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bPreviousPolygonChannel);
		PollNavigationInsightsGates();
		for (int32 Frame = 0; Frame < 4 * 100 &&
			(FNavigationRecordingTestAccess::GetState().PendingTiles > 0 ||
				FNavigationRecordingTestAccess::GetState().QueuedRecords > 0); ++Frame)
		{
			TickFrame();
		}

		SecondRecorder.RecordRemoval(*SecondFixture.NavMesh);
		FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	}

	TArray<FIntPoint> ExactMarkedTiles;
	for (int32 Column = 0; Column < 130; ++Column)
	{
		ExactMarkedTiles.Emplace(Column, 0);
	}

	FNavMeshDirtyDebugBox CappedDirtyEvent;
	CappedDirtyEvent.Sequence = Sequence++;
	CappedDirtyEvent.TileMarks = ExactMarkedTiles.Num();
	CappedDirtyEvent.MarkedTiles.Append(ExactMarkedTiles.GetData(), 64);
	RecordNavMeshDirtyMarkedTiles(*Fixture.NavMesh, CappedDirtyEvent, ExactMarkedTiles);
	const TArray<FString> Continuations = FNavigationRecordingTestAccess::GetQueuedTexts();
	if (!TestEqual(TEXT("An exact 130-column request emits two bounded continuations"), Continuations.Num(), 2))
	{
		return false;
	}

	for (int32 RowIndex = 0; RowIndex < Continuations.Num(); ++RowIndex)
	{
		const FString& Row = Continuations[RowIndex];
		int32 Separators = 0;
		for (const TCHAR Character : Row)
		{
			Separators += Character == TEXT(',') ? 1 : 0;
		}

		TestEqual(TEXT("A continuation contains at most 64 coordinates"), Separators, RowIndex == 0 ? 63 : 1);
		TestTrue(TEXT("Continuation rows retain the request sequence and exact count"),
			Row.StartsWith(FString::Printf(TEXT("DirtyMarks: sequence=%llu tile_marks=130 "), CappedDirtyEvent.Sequence)));
	}

	TestTrue(TEXT("The first continuation spans columns 64 through 127"),
		Continuations[0].Contains(TEXT("64:0,65:0")) && Continuations[0].Contains(TEXT(",127:0")));
	TestTrue(TEXT("The final continuation retains columns beyond the second cap"),
		Continuations[1].Contains(TEXT("128:0,129:0")));
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	{
		FNavMeshDirtyStats BeforeRecording;
		const double CollectionTime = FPlatformTime::Seconds();
		const FNavigationDirtyArea Area(FBox(FVector::ZeroVector, FVector(1300., 100., 100.)), ENavigationDirtyFlag::Geometry);
		BeforeRecording.RecordDirtyGeometry(Area, CollectionTime, ExactMarkedTiles, ExactMarkedTiles.Num());
		const FNavMeshDirtyDebugSnapshot RecordingBaseline = BeforeRecording.GetDebugSnapshot(CollectionTime);
		if (!TestEqual(TEXT("A dirty request before recording retains its baseline box"), RecordingBaseline.Boxes.Num(), 1))
		{
			return false;
		}

		FNavigationPolygonRecordingExtension Extension;
		Async(EAsyncExecution::Thread, [&Extension]()
		{
			Extension.RecordingStarted();
		}).Get();
		RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, RecordingBaseline.Boxes[0], true);
		const TArray<FString> BaselineRows = FNavigationRecordingTestAccess::GetQueuedTexts();
		TestEqual(TEXT("A pre-recording 130-column request writes one baseline row and two continuations"), BaselineRows.Num(), 3);
		TestTrue(TEXT("The recording baseline includes marks beyond both preview caps"),
			BaselineRows.ContainsByPredicate([](const FString& Text)
			{
				return Text.StartsWith(TEXT("DirtyMarks:")) && Text.Contains(TEXT("128:0,129:0"));
			}));
		FNavMeshDirtyDebugBox Transition;
		Transition.Tile = FIntPoint(70, 80);
		Transition.Kind = ENavMeshDirtyDebugBoxKind::QueuedTile;
		Transition.WorldTimeStamp = 17.;
		RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, Transition);
		RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, Transition, true);
		TestTrue(TEXT("The initial baseline preserves a live transition's captured time"),
			FNavigationRecordingTestAccess::GetPendingTileTimeStamps().Contains(17.));
		TestTrue(TEXT("An event admitted after worker channel activation enters the recording"),
			QueueNavMeshDirtyDebugText(*Fixture.NavMesh, TEXT("Frame: early_start=1")));
		const FNavigationRecordingTestState BeforeStart = FNavigationRecordingTestAccess::GetState();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		const FNavigationRecordingTestState AfterStart = FNavigationRecordingTestAccess::GetState();
		TestEqual(TEXT("Deferred game-thread startup preserves early admitted text"), AfterStart.QueuedRecords, BeforeStart.QueuedRecords);
		TestEqual(TEXT("Deferred game-thread startup preserves early admitted tiles"), AfterStart.PendingTiles, BeforeStart.PendingTiles);
		TestTrue(TEXT("Deferred startup retains the live transition alongside its baseline"),
			FNavigationRecordingTestAccess::GetPendingTileTimeStamps().Contains(17.));
	}
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	StopNavigationDirtyDebugRecording();
	PollNavigationDirtyDebugRecording();

	const ENavigationDebugRecordKind PreviousKinds[] = {ENavigationDebugRecordKind::Text,
		ENavigationDebugRecordKind::Histogram, ENavigationDebugRecordKind::Polygon};
	for (const ENavigationDebugRecordKind Kind : PreviousKinds)
	{
		FNavigationDebugRecord PreviousRecord;
		PreviousRecord.Owner = Fixture.NavMesh;
		PreviousRecord.Kind = Kind;
		PreviousRecord.TimeStamp = 123.;
		TestTrue(TEXT("Each record kind can remain queued across a session boundary"),
			FNavigationRecordingTestAccess::Enqueue(MoveTemp(PreviousRecord), FPlatformTime::Seconds()));
	}

	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, LayeredEvent);
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("The previous session retains all three queued record kinds"), State.QueuedRecords, 3);
	TestEqual(TEXT("The previous session also retains a coalesced tile"), State.PendingTiles, 1);
	StopNavigationDirtyDebugRecording();
	PollNavigationDirtyDebugRecording();
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("A new session discards the previous session's queued records"), State.QueuedRecords, 0);
	TestEqual(TEXT("A new session discards the previous session's coalesced tiles"), State.PendingTiles, 0);
	TestTrue(TEXT("The new session accepts a fresh row"),
		QueueNavMeshDirtyDebugText(*Fixture.NavMesh, TEXT("Frame: pending=0 running=0 completed=0 build_ms=0.000")));
	RecordNavMeshDirtyDebugEvent(*Fixture.NavMesh, LayeredEvent);
	PollNavigationDirtyDebugRecording();
	State = FNavigationRecordingTestAccess::GetState();
	TestEqual(TEXT("Another poll preserves this session's fresh queued row"), State.QueuedRecords, 1);
	TestEqual(TEXT("Another poll preserves this session's fresh coalesced tile"), State.PendingTiles, 1);
	FNavigationTileRemovalTestAccess::DrainQueuedPolygons();
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		FNavigationDebugRecord Blocker;
		Blocker.Owner = Leftover;
		FNavigationRecordingTestAccess::Enqueue(MoveTemp(Blocker), FPlatformTime::Seconds());
	}
	TestTrue(TEXT("An unregistered owner's text row is still accepted when the backlog is full"),
		QueueNavMeshDirtyDebugText(*Leftover, TEXT("Frame: pending=0")));
	TestEqual(TEXT("Non-polygon text creates no resend marker"), FNavigationRecordingTestAccess::GetState().ResendOwners, 0);
	Recorder.RecordRemoval(*Leftover);
	TestEqual(TEXT("Removal leaves resend empty without a registered recorder state"),
		FNavigationRecordingTestAccess::GetState().ResendOwners, 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationVerboseStateTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.VerboseStateResumes",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationVerboseStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active recording owns the queue; the isolated verbose-state test is skipped."));

		return true;
	}

	IConsoleVariable* const Verbose = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.Verbose"));
	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	if (!TestNotNull(TEXT("The verbose toggle exists"), Verbose)
		|| !TestNotNull(TEXT("The recording allowance exists"), Allowance))
	{
		return false;
	}

	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("An isolated verbose-state world exists"), Fixture.Initialize()))
	{
		return false;
	}

	const int32 PreviousVerbose = Verbose->GetInt();
	const int32 PreviousAllowance = Allowance->GetInt();
	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
		StopNavigationDirtyDebugRecording();
		Verbose->SetWithCurrentPriority(PreviousVerbose);
		Allowance->SetWithCurrentPriority(PreviousAllowance);
	};
	Verbose->SetWithCurrentPriority(1);
	Allowance->SetWithCurrentPriority(1);
	ToggleNavigationEventsChannel(true);
	PollNavigationInsightsGates();
	FNavigationDirtyDebugRecorder Recorder;
	Recorder.Tick(*Fixture.NavigationSystem);
	FNavigationDirtyDebugRecorder::FNavDataState& State = Recorder.States.FindChecked(Fixture.NavMesh);
	// Seed the previously recorded objects; the current system has neither object after their removal.
	State.Bounds.Add(77, FBox(FVector::ZeroVector, FVector(10.)));
	State.Invokers.Add(88, {});
	FNavMeshDirtyIssue PreviousIssue;
	PreviousIssue.Rule = TEXT("Fixture");
	PreviousIssue.Bounds = FBox(FVector::ZeroVector, FVector(10.));
	State.Issues.Add(55, PreviousIssue);
	const FString RecordedFrame = State.Frame;
	Verbose->SetWithCurrentPriority(0);
	GetNavigationInsightsObserver().OnTileQueued(Fixture.NavMesh, FIntPoint(17, 23));
	Recorder.Tick(*Fixture.NavigationSystem);
	TestTrue(TEXT("Suppressed bounds removals retain their recorded state"), State.Bounds.Contains(77));
	TestTrue(TEXT("Suppressed invoker removals retain their recorded state"), State.Invokers.Contains(88));
	TestEqual(TEXT("Suppressed frame changes retain their recorded state"), State.Frame, RecordedFrame);
	TestTrue(TEXT("Verbose-off retains the previously active issue identity"), State.Issues.Contains(55));
	const FString Suppressed = FString::Join(FNavigationRecordingTestAccess::GetQueuedTexts(), TEXT("\n"));
	TestFalse(TEXT("Verbose-off suppresses the removed bounds row"), Suppressed.Contains(TEXT("Bounds: id=77 state=Removed")));
	TestFalse(TEXT("Verbose-off suppresses the removed invoker row"), Suppressed.Contains(TEXT("Invokers: id=88 state=Removed")));
	TestFalse(TEXT("Verbose-off suppresses the changed frame row"), Suppressed.Contains(TEXT("Frame: pending=1")));
	Verbose->SetWithCurrentPriority(1);
	Recorder.Tick(*Fixture.NavigationSystem);
	const FNavigationDirtyDebugRecorder::FNavDataState& ResumedState = Recorder.States.FindChecked(Fixture.NavMesh);
	TestTrue(TEXT("Re-enabling verbose commits the current empty bounds set"), ResumedState.Bounds.IsEmpty());
	TestTrue(TEXT("Re-enabling verbose commits the current empty invoker set"), ResumedState.Invokers.IsEmpty());
	TestTrue(TEXT("Re-enabling verbose commits the changed frame"), ResumedState.Frame != RecordedFrame);
	const FString Queued = FString::Join(FNavigationRecordingTestAccess::GetQueuedTexts(), TEXT("\n"));
	TestTrue(TEXT("Re-enabling verbose resets stale bounds, invokers and tiles with a new baseline"),
		Queued.Contains(TEXT("Baseline: state=Begin")));
	TestTrue(TEXT("Re-enabling verbose records the missing frame change"), Queued.Contains(TEXT("Frame: pending=1")));
	TestTrue(TEXT("Resuming verbose closes a resolved issue with its previous identity"),
		Queued.Contains(TEXT("Issue: id=55 active=0")));
	TestTrue(TEXT("The new baseline republishes the previous active identity before closing it"),
		Queued.Contains(TEXT("Issue: id=55 active=1")));
	TestFalse(TEXT("The inactive issue leaves the recorder's active identity map"), ResumedState.Issues.Contains(55));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationBaselineOmissionTest,
	"System.Navigation.Insights.DirtyStats.RecordingThroughput.BaselineOmissionsAreNotDrops",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationBaselineOmissionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested()
		|| IsNavigationTileDebugEnabled() || IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active recording owns the queue; the isolated baseline test is skipped."));

		return true;
	}

	IConsoleVariable* const Allowance = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Recording.RecordsPerFrame"));
	if (!TestNotNull(TEXT("The recording allowance exists"), Allowance))
	{
		return false;
	}

	const int32 PreviousAllowance = Allowance->GetInt();
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("An isolated baseline world exists"), Fixture.Initialize()))
	{
		return false;
	}

	ON_SCOPE_EXIT
	{
		ToggleNavigationEventsChannel(false);
		PollNavigationInsightsGates();
		StopNavigationDirtyDebugRecording();
		Allowance->SetWithCurrentPriority(PreviousAllowance);
	};
	// One record per frame keeps the baseline rows queued, so the test reads them before they are written.
	Allowance->SetWithCurrentPriority(1);
	if (!TestTrue(TEXT("State rows enable through their real channel"), UE::Trace::ToggleChannel(TEXT("NavigationEvents"), true)))
	{
		return false;
	}

	PollNavigationInsightsGates();
	GetNavigationInsightsObserver().OnNavDataRegistered(Fixture.NavMesh);
	// The baseline keeps at most MaxDirtyEvents dirty areas; the snapshot skips the rest on purpose.
	for (int32 Index = 0; Index < FNavMeshDirtyStats::MaxDirtyEvents + 3; ++Index)
	{
		const FBox Bounds(FVector(Index * 10., 0., 0.), FVector(Index * 10. + 5., 5., 5.));
		Fixture.NavigationSystem->AddDirtyArea(Bounds, ENavigationDirtyFlag::All);
		AddNavigationInsightsBaselineDirtyArea(*Fixture.NavMesh, Bounds, static_cast<int32>(ENavigationDirtyFlag::All));
	}

	FNavigationDirtyDebugRecorder Recorder;
	Recorder.Tick(*Fixture.NavigationSystem);
	const TArray<FString> Texts = FNavigationRecordingTestAccess::GetQueuedTexts();
	const FString* const End = Texts.FindByPredicate([](const FString& Text)
	{
		return Text.StartsWith(TEXT("Baseline: state=End"));
	});
	if (!TestNotNull(TEXT("The baseline ends with an End row"), End))
	{
		return false;
	}

	int32 Omitted = 0;
	TestTrue(TEXT("The End row reports what the snapshot skipped"), FParse::Value(**End, TEXT("omitted="), Omitted));
	TestTrue(TEXT("Every dirty area past the baseline limit is reported as skipped"), Omitted >= 3);
	TestTrue(TEXT("Skipped areas are not counted as dropped records"), End->Contains(TEXT("truncated=0 dropped=0")));
	TestEqual(TEXT("Skipped areas leave no per-navmesh drop count for the incomplete data warning"),
		FNavigationRecordingTestAccess::GetState().OwnerDropEntries, 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPlayerViewerNameTest,
	"System.Navigation.Insights.Runtime.Viewers.AccountIdsUsePlayerNumbersAndDisplayNamesSurvive",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationPlayerViewerNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	const FString AccountId(TEXT("EM018YRK-0BF3DABB45A32C5927685696539C15B6"));
	TestEqual(TEXT("Account-id player names use the 1-based player label"),
		GetNavigationPlayerViewerName(AccountId, AccountId, 1), FText::Format(NSLOCTEXT("NavigationViewers", "PlayerNumber", "Player {0}"), FText::AsNumber(1)).ToString());
	TestEqual(TEXT("Empty names use the player's iteration number"),
		GetNavigationPlayerViewerName(FString(), AccountId, 2), FText::Format(NSLOCTEXT("NavigationViewers", "PlayerNumber", "Player {0}"), FText::AsNumber(2)).ToString());
	TestEqual(TEXT("A real display name is retained"),
		GetNavigationPlayerViewerName(TEXT("Ada"), AccountId, 3), FString(TEXT("Ada")));
	TestEqual(TEXT("An absent net id cannot replace a real display name"),
		GetNavigationPlayerViewerName(TEXT("Ada"), FString(), 4), FString(TEXT("Ada")));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationEditorViewpointRevocationTest,
	"System.Navigation.Insights.Runtime.Viewers.PlayRevocationDropsOnlyItsEditorCameraBeforeLifetimeExpiry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationEditorViewpointRevocationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationInsightsCollectionRequested() || IsNavigationTileDebugEnabled()
		|| IsNavigationEventsChannelEnabled() || IsNavigationPathfindingEnabled())
	{
		AddInfo(TEXT("An active recording owns navigation state; this isolated fixture is skipped."));
		return true;
	}

	ClearNavigationEditorViewpoints();
	ON_SCOPE_EXIT
	{
		ClearNavigationEditorViewpoints();
	};
	const FGuid FirstEditor = FGuid::NewGuid();
	const FGuid SecondEditor = FGuid::NewGuid();
	TestTrue(TEXT("First editor camera is retained"),
		SetNavigationEditorViewpoint(FirstEditor, FVector(100.), 10., 0.));
	TestTrue(TEXT("Second editor camera is retained"),
		SetNavigationEditorViewpoint(SecondEditor, FVector(200.), 10., 0.));
	const uint64 SecondViewer = GetNavigationEditorViewerId(SecondEditor);
	TestTrue(TEXT("Play revocation is accepted"), SetNavigationEditorViewpoint(FirstEditor, FVector(100.), 0., 1.));
	TestEqual(TEXT("Revoked editor camera disappears before its lifetime ends"),
		GetNavigationEditorViewerId(FirstEditor), uint64(0));
	TestEqual(TEXT("Another editor camera retains its identity"), GetNavigationEditorViewerId(SecondEditor), SecondViewer);
	TestEqual(TEXT("Runtime records only the remaining editor camera"), GetNavigationEditorViewpoints(1.).Num(), 1);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationCoordinateBacklogTest,
	"System.Navigation.Insights.Rewind.Polygons.CoordinateBacklog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationCoordinateBacklogTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated backlog test is skipped."));

		return true;
	}

	IConsoleVariable* const Window = IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles"));
	if (!TestNotNull(TEXT("The viewer window control exists"), Window))
	{
		return false;
	}

	const int32 PreviousWindow = Window->GetInt();
	ON_SCOPE_EXIT
	{
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		Window->SetWithCurrentPriority(PreviousWindow);
	};
	Window->SetWithCurrentPriority(63);
	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The backlog fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The backlog fixture creates Detour storage"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("The backlog fixture owns its mesh"), Mesh))
	{
		return false;
	}

	Fixture.World->ViewLocationsRenderedLastFrame = {
		FVector(-Mesh->m_params.orig[0] - 1., -Mesh->m_params.orig[2] - 1., Mesh->m_params.orig[1])};
	UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
	FNavigationTileDebugRecorder Recorder;
	for (int32 X = -31; X <= 31; ++X)
	{
		for (int32 Y = -31; Y <= 31; ++Y)
		{
			if (X != 0 || Y != 0)
			{
				FNavigationInsightsTestAccess::ScheduleTileCoordinate(Recorder, FIntPoint(X, Y), 1.);
			}
		}
	}

	FNavigationInsightsTestAccess::ScheduleTileCoordinate(Recorder, FIntPoint::ZeroValue, 1.);
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.NavMesh, {}, 1., Records);
	TestEqual(TEXT("A large backlog visits only 64 coordinates"), FNavigationInsightsTestAccess::GetCoordinateVisits(Recorder), 64);
	dtTileRef StreamedTile = 0;
	if (!TestTrue(TEXT("A tile arrives after its visibility request"), Private::AddTestTile(*Mesh, 0, StreamedTile)))
	{
		return false;
	}

	bool bCaptured = false;
	for (int32 Frame = 0; Frame < 100 && !bCaptured; ++Frame)
	{
		const double Time = 2. + Frame * 0.1;
		Records.Reset();
		Recorder.Collect(*Fixture.NavMesh, {}, Time, Records);
		TestTrue(TEXT("Every retry pass stays within the coordinate work allowance"),
			FNavigationInsightsTestAccess::GetCoordinateVisits(Recorder) <= 64);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.Tile == FIntVector::ZeroValue)
			{
				bCaptured = true;
				TestEqual(TEXT("Newly streamed geometry uses its capture time"), Record.TimeStamp, Time);
			}
		}
	}

	TestTrue(TEXT("The persistent queue eventually captures the streamed tile"), bCaptured);

	return !HasAnyErrors();
}

namespace UE::Navigation::Private
{
	/** Sets console variables for one test and restores them, with the tile channel and the request queue, on exit. */
	class FPathTileTestScope
	{
	public:
		FPathTileTestScope()
		{
			FNavigationInsightsTestAccess::ClearPathTileRequests();
			UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true);
			Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("1"));
			Set(TEXT("ai.debug.nav.Tiles.PathTiles"), TEXT("1"));
			Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("8"));
			Set(TEXT("ai.debug.nav.Tiles.PathTileBudgetPercent"), TEXT("25"));
			Set(TEXT("ai.debug.nav.Tiles.PathTilePinSeconds"), TEXT("60"));
			Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("65536"));
		}

		~FPathTileTestScope()
		{
			FNavigationInsightsTestAccess::ClearPathTileRequests();
			UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
			for (int32 Index = Saved.Num() - 1; Index >= 0; --Index)
			{
				Saved[Index].Key->SetWithCurrentPriority(*Saved[Index].Value);
			}
		}

		void Set(const TCHAR* Name, const TCHAR* Value)
		{
			IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			if (ensureMsgf(Variable, TEXT("Console variable %s exists"), Name))
			{
				Saved.Emplace(Variable, Variable->GetString());
				Variable->SetWithCurrentPriority(Value);
			}
		}

	private:
		TArray<TPair<IConsoleVariable*, FString>> Saved;
	};

	/** A real Detour mesh with tiny tiles at chosen coordinates and one viewer whose window is a single tile. */
	struct FPathTileFixture
	{
		FRecordingTestWorld World;
		TMap<FIntPoint, dtTileRef> Refs;
		FIntPoint Viewer = FIntPoint::ZeroValue;

		bool Initialize()
		{
			if (!World.Initialize())
			{
				return false;
			}

			World.NavMesh->TilePoolSize = 512;
			World.NavMesh->TileNumberHardLimit = 512;
			FViewerWindowTestGenerator Generator(*World.NavMesh);
			Generator.Init();
			const dtNavMesh* const Mesh = Generator.ConstructTiledNavMesh() ? World.NavMesh->GetRecastMesh() : nullptr;
			if (!Mesh)
			{
				return false;
			}

			const FVector Location(-Mesh->m_params.orig[0] - 1., -Mesh->m_params.orig[2] - 1., Mesh->m_params.orig[1]);
			World.World->ViewLocationsRenderedLastFrame = {Location};
			int32 X = 0;
			int32 Y = 0;
			if (!World.NavMesh->GetNavMeshTileXY(Location, X, Y))
			{
				return false;
			}

			Viewer = FIntPoint(X, Y);

			return true;
		}

		bool AddTile(const FIntPoint& Coordinate)
		{
			dtNavMesh* const Mesh = World.NavMesh->GetRecastMesh();
			dtTileRef Ref = 0;
			if (!Mesh || !AddTestTile(*Mesh, 0, Ref, 0, Coordinate.X, Coordinate.Y))
			{
				return false;
			}

			Refs.Add(Coordinate, Ref);

			return true;
		}

		bool RebuildTile(const FIntPoint& Coordinate)
		{
			dtNavMesh* const Mesh = World.NavMesh->GetRecastMesh();
			return Mesh && dtStatusSucceed(Mesh->removeTile(Refs.FindChecked(Coordinate), nullptr, nullptr)) && AddTile(Coordinate);
		}

		FNavigationPathTileRequest MakeRequest(double Time, const TArray<FIntPoint>& Coordinates) const
		{
			FNavigationPathTileRequest Request;
			Request.NavData = World.NavMesh;
			Request.RecordingTime = Time;
			for (const FIntPoint& Coordinate : Coordinates)
			{
				Request.Tiles.Add({Coordinate, {static_cast<uint64>(Refs.FindChecked(Coordinate))}});
			}

			return Request;
		}
	};

	static int32 CountPathSnapshots(const TArray<FNavigationTileDebugRecord>& Records)
	{
		int32 Count = 0;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			Count += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile;
		}

		return Count;
	}

	/** Marks snapshots as written to the trace, which is what lets the next capture of the same content deduplicate. */
	static void CommitDeliveries(const TArray<FNavigationTileDebugRecord>& Records)
	{
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.SnapshotDelivery)
			{
				Record.SnapshotDelivery->bDelivered = true;
				Record.SnapshotDelivery->CommittedHash = Record.SnapshotDelivery->CapturedHash;
			}
		}
	}

	static int32 CountRemovals(const TArray<FNavigationTileDebugRecord>& Records, const FIntPoint& Coordinate)
	{
		int32 Count = 0;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			Count += Record.Kind == ENavigationTileDebugRecordKind::TileRemoved && Record.Tile.X == Coordinate.X
				&& Record.Tile.Y == Coordinate.Y;
		}

		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileRequestGenerationTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.RequestGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileRequestGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));
		return true;
	}

	Private::FPathTileTestScope Scope;
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	const FIntPoint Tile = Fixture.Viewer + FIntPoint(10, 0);
	if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tile)))
	{
		return false;
	}

	FNavigationInsightsTestAccess::EnqueuePathTileRequestAcrossClear(Fixture.MakeRequest(1., {Tile}));
	TestEqual(TEXT("A producer that started before a clear cannot refill the queue"),
		FNavigationInsightsTestAccess::GetPathTileRequestCount(), 0);
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(2., {Tile}));
	TestEqual(TEXT("A producer that started after a clear can enqueue"),
		FNavigationInsightsTestAccess::GetPathTileRequestCount(), 1);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileCompleteTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Complete",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileCompleteTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	TArray<FIntPoint> Tiles;
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index, 0));
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tiles.Last())))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	TestEqual(TEXT("Without a request nothing is captured outside the window"), Private::CountPathSnapshots(Records), 0);
	// A corridor of twelve tiles: every tile is captured, the build limits only spread the builds over time.
	FNavigationPathTileRequest Request = Fixture.MakeRequest(1., Tiles);
	EnqueueNavigationPathTileRequest(MoveTemp(Request));
	TestEqual(TEXT("The request waits in the guarded queue as one entry per tile"),
		FNavigationInsightsTestAccess::GetPathTileRequestCount(), 12);
	TSet<FIntPoint> Captured;
	int32 MaximumPerCollect = 0;
	for (int32 Step = 1; Step <= 40; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 1. + Step * 0.1, Records);
		MaximumPerCollect = FMath::Max(MaximumPerCollect, Private::CountPathSnapshots(Records));
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile)
			{
				Captured.Add(FIntPoint(Record.Tile.X, Record.Tile.Y));
				TestEqual(TEXT("A path tile uses the collection time"), Record.TimeStamp, 1. + Step * 0.1);
			}

			TestFalse(TEXT("Pinned path tiles outside the window are not removed by the window pass"),
				Record.Kind == ENavigationTileDebugRecordKind::TileRemoved);
		}
	}

	TestEqual(TEXT("At most two path tiles are built per collect"), MaximumPerCollect, 2);
	TestEqual(TEXT("A pathfind records every tile it crosses"), Captured.Num(), Tiles.Num());
	for (const FIntPoint& Tile : Tiles)
	{
		TestTrue(TEXT("Each crossed tile is captured"), Captured.Contains(Tile));
	}

	TestEqual(TEXT("Twelve builds happened"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 12);
	TestEqual(TEXT("Twelve tiles stay pinned"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 12);
	TestEqual(TEXT("Nothing is left pending"), FNavigationInsightsTestAccess::GetPendingPathTileCount(Recorder), 0);
	TestEqual(TEXT("No tile is dropped"), FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileDedupeTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Dedupe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileDedupeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	// One frame of 1200 pathfinds over the same corridor of 40 tiles, as a crowd walking one road produces.
	constexpr int32 PathfindCount = 1200;
	constexpr int32 CorridorTiles = 40;
	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("120"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1073741824"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	TArray<FIntPoint> Tiles;
	for (int32 Index = 0; Index < CorridorTiles; ++Index)
	{
		Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index % 20, Index / 20));
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tiles.Last())))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	ResetNavigationPathTileStats();
	for (int32 Pathfind = 0; Pathfind < PathfindCount; ++Pathfind)
	{
		EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1. + Pathfind * 1.e-4, Tiles));
	}

	TestEqual(TEXT("The queue holds one entry per tile, not one per pathfind"),
		FNavigationInsightsTestAccess::GetPathTileRequestCount(), CorridorTiles);
	TestEqual(TEXT("Every repeated tile was merged"), GetNavigationPathTileStats().TilesMerged,
		static_cast<int64>(CorridorTiles) * (PathfindCount - 1));
	TSet<FIntPoint> Captured;
	for (int32 Step = 1; Step <= 40; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 1.2 + Step * 0.1, Records);
		Private::CommitDeliveries(Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile)
			{
				Captured.Add(FIntPoint(Record.Tile.X, Record.Tile.Y));
				TestEqual(TEXT("Each snapshot uses its collection time"), Record.TimeStamp, 1.2 + Step * 0.1);
			}
		}
	}

	TestEqual(TEXT("Every tile of the corridor is captured"), Captured.Num(), CorridorTiles);
	TestEqual(TEXT("The burst needs one build per tile"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), CorridorTiles);
	TestEqual(TEXT("No tile is dropped"), FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder), 0);

	// The same tiles again, long after the last comparison: each tile is compared once more because an in-place edit
	// keeps its reference, and unchanged content produces no snapshot.
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(10., Tiles));
	int32 RecheckSnapshots = 0;
	for (int32 Step = 1; Step <= 40; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 10. + Step * 0.01, Records);
		RecheckSnapshots += Private::CountPathSnapshots(Records);
	}

	TestEqual(TEXT("Unchanged tiles produce no snapshot when they are compared again"), RecheckSnapshots, 0);
	TestEqual(TEXT("Every captured tile is compared again once"),
		FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), CorridorTiles * 2);

	// Inside the recheck interval the same reference is served by the pin alone.
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(10.5, Tiles));
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 10.5, Records);
	TestEqual(TEXT("A recently compared tile at the same reference is not compared again"),
		FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), CorridorTiles * 2);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileRatesTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Rates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileRatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("3"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	TArray<FIntPoint> Tiles;
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index, 0));
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tiles.Last())))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1., Tiles));
	for (int32 Step = 1; Step <= 9; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 1. + Step * 0.1, Records);
	}

	TestEqual(TEXT("Three builds per second are the limit"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 3);
	for (int32 Step = 1; Step <= 80; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 2. + Step * 0.1, Records);
	}

	TestEqual(TEXT("The limit delays the remaining builds but drops none"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 12);
	TestEqual(TEXT("Nothing is left pending"), FNavigationInsightsTestAccess::GetPendingPathTileCount(Recorder), 0);
	TestEqual(TEXT("No tile is dropped"), FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileBurstTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Burst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileBurstTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	// Twenty-five pathfinds in three seconds, each crossing eight tiles that overlap the previous pathfind by four.
	constexpr int32 PathfindCount = 25;
	constexpr int32 TilesPerRequest = 8;
	constexpr int32 StrideTiles = 4;
	constexpr int32 DistinctTiles = PathfindCount * StrideTiles;
	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("24"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1073741824"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	TArray<FIntPoint> Tiles;
	for (int32 Index = 0; Index < DistinctTiles + TilesPerRequest; ++Index)
	{
		Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index % 50, Index / 50));
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tiles.Last())))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	TSet<FIntPoint> Captured;
	int32 NextRequest = 0;
	for (int32 Step = 1; Step <= 160; ++Step)
	{
		const double Time = 1. + Step * 0.1;
		while (NextRequest < PathfindCount && 1. + NextRequest * 0.12 <= Time)
		{
			TArray<FIntPoint> Crossed;
			for (int32 Offset = 0; Offset < TilesPerRequest; ++Offset)
			{
				Crossed.Add(Tiles[NextRequest * StrideTiles + Offset]);
			}

			EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1. + NextRequest * 0.12, Crossed));
			++NextRequest;
		}

		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, Time, Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile)
			{
				Captured.Add(FIntPoint(Record.Tile.X, Record.Tile.Y));
			}
		}
	}

	const int32 Builds = FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder);
	AddInfo(FString::Printf(TEXT("PathTileBurst requested=%d builds=%d captured=%d dropped=%d bytes_per_tile=%.0f"),
		DistinctTiles + TilesPerRequest - StrideTiles, Builds, Captured.Num(),
		FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder),
		Builds > 0 ? static_cast<double>(FNavigationInsightsTestAccess::GetPathTileBytes(Recorder)) / Builds : 0.));
	TestEqual(TEXT("Every tile a three second burst of pathfinds crosses is captured"),
		Captured.Num(), DistinctTiles + TilesPerRequest - StrideTiles);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileLifecycleTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilePinSeconds"), TEXT("1"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	const FIntPoint Far = Fixture.Viewer + FIntPoint(10, 0);
	const FIntPoint Rebuilt = Fixture.Viewer + FIntPoint(11, 0);
	if (!TestTrue(TEXT("The far tile exists"), Fixture.AddTile(Far)) || !TestTrue(TEXT("The rebuilt tile exists"), Fixture.AddTile(Rebuilt))
		|| !TestTrue(TEXT("The window tile exists"), Fixture.AddTile(Fixture.Viewer)))
	{
		return false;
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);

	// A tile that is already inside the window is owned by the window and never captured as a path tile.
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1., {Fixture.Viewer, Far}));
	// A rebuilt tile gets a new salt, so the reference in the request is stale and the tile is skipped.
	FNavigationPathTileRequest Stale = Fixture.MakeRequest(1., {Rebuilt});
	if (!TestTrue(TEXT("The tile rebuilds"), Fixture.RebuildTile(Rebuilt)))
	{
		return false;
	}

	EnqueueNavigationPathTileRequest(MoveTemp(Stale));
	TArray<FNavigationTileDebugRecord> All;
	for (int32 Step = 1; Step <= 4; ++Step)
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, 1. + Step * 0.1, Records);
		All.Append(Records);
	}

	TestEqual(TEXT("Only the far tile becomes a path tile"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 1);
	TestEqual(TEXT("One tile is pinned"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 1);
	TestEqual(TEXT("The stale reference captured nothing"), Private::CountPathSnapshots(All), 1);
	TestEqual(TEXT("A pinned tile is not removed"), Private::CountRemovals(All, Far), 0);

	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 3., Records);
	TestEqual(TEXT("The pin expires with one removal"), Private::CountRemovals(Records, Far), 1);
	TestEqual(TEXT("No pin is left"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 0);

	// The kill switch refuses new requests and releases existing pins with a removal.
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(3., {Far}));
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 3.1, Records);
	TestEqual(TEXT("The tile is pinned again"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 1);
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTiles"), TEXT("0"));
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(3.1, {Far}));
	TestEqual(TEXT("A disabled feature refuses requests"), FNavigationInsightsTestAccess::GetPathTileRequestCount(), 0);
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 3.2, Records);
	TestEqual(TEXT("Disabling releases the pin with a removal"), Private::CountRemovals(Records, Far), 1);
	TestEqual(TEXT("No pin is left after disabling"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileLayersTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Layers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileLayersTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.World.NavMesh->GetRecastMesh();
	const FIntPoint Far = Fixture.Viewer + FIntPoint(10, 0);
	dtTileRef LowerRef = 0;
	dtTileRef UpperRef = 0;
	if (!TestNotNull(TEXT("The Detour mesh exists"), Mesh)
		|| !TestTrue(TEXT("The lower layer exists"), Private::AddTestTile(*Mesh, 0, LowerRef, 0, Far.X, Far.Y))
		|| !TestTrue(TEXT("The upper layer exists"), Private::AddTestTile(*Mesh, 1, UpperRef, 0, Far.X, Far.Y)))
	{
		return false;
	}

	const auto MakeLayerRequest = [&Fixture, Far](double Time, TArray<uint64> Refs)
	{
		FNavigationPathTileRequest Request;
		Request.NavData = Fixture.World.NavMesh;
		Request.RecordingTime = Time;
		Refs.Sort();
		Request.Tiles.Add({Far, MoveTemp(Refs)});

		return Request;
	};
	const auto CollectFor = [&Fixture](FNavigationTileDebugRecorder& Recorder, double FirstTime, int32 Steps)
	{
		TArray<FNavigationTileDebugRecord> All;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			TArray<FNavigationTileDebugRecord> Records;
			Recorder.Collect(*Fixture.World.NavMesh, {}, FirstTime + Step * 0.1, Records);
			Private::CommitDeliveries(Records);
			All.Append(Records);
		}

		return All;
	};

	// A request with only the old reference of one layer is stale once that layer is rebuilt, even though the other layer is live.
	FNavigationTileDebugRecorder Recorder;
	CollectFor(Recorder, 1., 1);
	FNavigationPathTileRequest Stale = MakeLayerRequest(1.1, {static_cast<uint64>(LowerRef), static_cast<uint64>(UpperRef)});
	dtTileRef RebuiltUpperRef = 0;
	if (!TestTrue(TEXT("The upper layer is removed"), dtStatusSucceed(Mesh->removeTile(UpperRef, nullptr, nullptr)))
		|| !TestTrue(TEXT("The upper layer is rebuilt"), Private::AddTestTile(*Mesh, 1, RebuiltUpperRef, 0, Far.X, Far.Y)))
	{
		return false;
	}

	EnqueueNavigationPathTileRequest(MoveTemp(Stale));
	TArray<FNavigationTileDebugRecord> All = CollectFor(Recorder, 1.2, 4);
	TestEqual(TEXT("A rebuilt layer makes the whole column request stale"), Private::CountPathSnapshots(All), 0);
	TestEqual(TEXT("Nothing is pinned for the stale column"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder), 0);

	// A request with every live layer reference captures both layers.
	EnqueueNavigationPathTileRequest(MakeLayerRequest(2., {static_cast<uint64>(LowerRef), static_cast<uint64>(RebuiltUpperRef)}));
	TestEqual(TEXT("The queue holds one entry for the column"), FNavigationInsightsTestAccess::GetPathTileRequestCount(), 1);
	All = CollectFor(Recorder, 2.1, 4);
	TestEqual(TEXT("Both layers of the column are captured"), Private::CountPathSnapshots(All), 2);
	TestTrue(TEXT("The column is pinned"), FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));

	// A rejected layer snapshot unpins the column, even though the other layer is still recorded.
	const FNavigationTileDebugRecord* Rejected = nullptr;
	for (const FNavigationTileDebugRecord& Record : All)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile && Record.Tile.Z == 1)
		{
			Rejected = &Record;
		}
	}

	if (!TestNotNull(TEXT("The upper layer snapshot exists"), Rejected) || Rejected == nullptr)
	{
		return false;
	}

	Recorder.RejectRecord(*Rejected);
	TestFalse(TEXT("Rejecting one layer of a pinned column removes the pin"),
		FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));

	// In-place edits keep the tile references, so a later pathfind recaptures the column after the recheck interval.
	EnqueueNavigationPathTileRequest(MakeLayerRequest(5., {static_cast<uint64>(LowerRef), static_cast<uint64>(RebuiltUpperRef)}));
	All = CollectFor(Recorder, 5.1, 3);
	TestTrue(TEXT("The column is pinned again"), FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));
	dtMeshTile* const LowerTile = const_cast<dtMeshTile*>(Mesh->getTileByRef(LowerRef));
	if (!TestNotNull(TEXT("The lower tile is live"), LowerTile))
	{
		return false;
	}

	LowerTile->polys[0].flags = 7;
	EnqueueNavigationPathTileRequest(MakeLayerRequest(5.5, {static_cast<uint64>(LowerRef), static_cast<uint64>(RebuiltUpperRef)}));
	All = CollectFor(Recorder, 5.6, 3);
	TestEqual(TEXT("A pinned column inside the recheck interval is not compared again"), Private::CountPathSnapshots(All), 0);
	EnqueueNavigationPathTileRequest(MakeLayerRequest(8., {static_cast<uint64>(LowerRef), static_cast<uint64>(RebuiltUpperRef)}));
	All = CollectFor(Recorder, 8.1, 3);
	TestEqual(TEXT("An in-place polygon flag edit is captured after the recheck interval"), Private::CountPathSnapshots(All), 1);

	// A layer the pathfind did not cross is not captured, and the recapture keeps the layers other pathfinds crossed.
	dtTileRef NewLayerRef = 0;
	if (!TestTrue(TEXT("A third layer appears after the pathfind"), Private::AddTestTile(*Mesh, 2, NewLayerRef, 0, Far.X, Far.Y)))
	{
		return false;
	}

	LowerTile->polys[0].flags = 9;
	EnqueueNavigationPathTileRequest(MakeLayerRequest(9.5, {static_cast<uint64>(LowerRef)}));
	All = CollectFor(Recorder, 9.5, 3);
	int32 LowerSnapshots = 0;
	for (const FNavigationTileDebugRecord& Record : All)
	{
		LowerSnapshots += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile && Record.Tile.Z == 0;
		TestFalse(TEXT("The uncrossed layer is not captured"),
			Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.Tile.Z == 2);
	}

	TestEqual(TEXT("The crossed layer is recaptured"), LowerSnapshots, 1);
	TestEqual(TEXT("The layers outside the filter keep their recorded state"), Private::CountRemovals(All, Far), 0);
	TestTrue(TEXT("The column stays pinned"), FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));

	// The queue is emptied when the recording epoch ends.
	EnqueueNavigationPathTileRequest(MakeLayerRequest(9., {static_cast<uint64>(LowerRef), static_cast<uint64>(RebuiltUpperRef)}));
	TestEqual(TEXT("A request waits in the queue"), FNavigationInsightsTestAccess::GetPathTileRequestCount(), 1);
	ClearNavigationPathTileRequests();
	TestEqual(TEXT("Clearing empties the queue"), FNavigationInsightsTestAccess::GetPathTileRequestCount(), 0);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileLayerFilterTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.LayerFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileLayerFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.World.NavMesh->GetRecastMesh();
	const FIntPoint Far = Fixture.Viewer + FIntPoint(10, 0);
	dtTileRef LowerRef = 0;
	dtTileRef UpperRef = 0;
	if (!TestNotNull(TEXT("The Detour mesh exists"), Mesh)
		|| !TestTrue(TEXT("The lower layer exists"), Private::AddTestTile(*Mesh, 0, LowerRef, 0, Far.X, Far.Y))
		|| !TestTrue(TEXT("The upper layer exists"), Private::AddTestTile(*Mesh, 1, UpperRef, 0, Far.X, Far.Y)))
	{
		return false;
	}

	const auto MakeLayerRequest = [&Fixture, Far](double Time, TArray<uint64> Refs)
	{
		FNavigationPathTileRequest Request;
		Request.NavData = Fixture.World.NavMesh;
		Request.RecordingTime = Time;
		Refs.Sort();
		Request.Tiles.Add({Far, MoveTemp(Refs)});

		return Request;
	};
	const auto CollectFor = [&Fixture](FNavigationTileDebugRecorder& Recorder, double FirstTime, int32 Steps)
	{
		TArray<FNavigationTileDebugRecord> All;
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			TArray<FNavigationTileDebugRecord> Records;
			Recorder.Collect(*Fixture.World.NavMesh, {}, FirstTime + Step * 0.1, Records);
			Private::CommitDeliveries(Records);
			All.Append(Records);
		}

		return All;
	};
	const auto CountLayerSnapshots = [](const TArray<FNavigationTileDebugRecord>& Records, int32 Layer)
	{
		int32 Count = 0;
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			Count += Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile && Record.Tile.Z == Layer;
		}

		return Count;
	};

	// A corridor on the lower layer of a two-layer column captures that layer alone.
	FNavigationTileDebugRecorder Recorder;
	CollectFor(Recorder, 1., 1);
	EnqueueNavigationPathTileRequest(MakeLayerRequest(1.5, {static_cast<uint64>(LowerRef)}));
	dtMeshTile* const LowerTile = const_cast<dtMeshTile*>(Mesh->getTileByRef(LowerRef));
	if (!TestNotNull(TEXT("The crossed layer still resolves by the same ref"), LowerTile))
	{
		return false;
	}
	LowerTile->polys[0].flags = 7;
	TArray<FNavigationTileDebugRecord> All = CollectFor(Recorder, 1.6, 3);
	TestEqual(TEXT("One layer is captured"), Private::CountPathSnapshots(All), 1);
	TestEqual(TEXT("The crossed layer is the captured one"), CountLayerSnapshots(All, 0), 1);
	TestEqual(TEXT("The other layer is not captured"), CountLayerSnapshots(All, 1), 0);
	for (const FNavigationTileDebugRecord& Record : All)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile)
		{
			TestEqual(TEXT("An in-place edit after the request is timestamped at collection"), Record.TimeStamp, 1.6);
		}
	}

	TestTrue(TEXT("The column is pinned"), FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));

	// A later corridor on the upper layer captures that layer and keeps the lower one recorded.
	EnqueueNavigationPathTileRequest(MakeLayerRequest(2., {static_cast<uint64>(UpperRef)}));
	All = CollectFor(Recorder, 2.1, 3);
	TestEqual(TEXT("The upper layer is captured"), CountLayerSnapshots(All, 1), 1);
	TestEqual(TEXT("The lower layer is not captured again"), CountLayerSnapshots(All, 0), 0);
	TestEqual(TEXT("The lower layer is not removed"), Private::CountRemovals(All, Far), 0);
	TestEqual(TEXT("Two builds happened"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 2);

	// Both layers are now captured, so a corridor over both is served by the pin.
	EnqueueNavigationPathTileRequest(MakeLayerRequest(2.3, {static_cast<uint64>(LowerRef), static_cast<uint64>(UpperRef)}));
	All = CollectFor(Recorder, 2.4, 1);
	TestEqual(TEXT("A pin with every crossed layer serves the pathfind without a build"),
		FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 2);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileOrderTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Order",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("1"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1073741824"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	const FIntPoint Older = Fixture.Viewer + FIntPoint(10, 0);
	const FIntPoint SameTime = Fixture.Viewer + FIntPoint(11, 0);
	const FIntPoint Newer = Fixture.Viewer + FIntPoint(12, 0);
	for (const FIntPoint& Tile : {Older, SameTime, Newer})
	{
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tile)))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	// The newest pathfind arrives first; of the two older pathfinds that share one time, the first to arrive goes first.
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(3., {Newer}));
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(2., {Older}));
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(2., {SameTime}));
	TArray<FIntPoint> BuildOrder;
	for (const double Time : {3., 4.1, 5.2})
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, Time, Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.bPathTile)
			{
				BuildOrder.Add(FIntPoint(Record.Tile.X, Record.Tile.Y));
			}
		}
	}

	if (TestEqual(TEXT("One tile is built per second"), BuildOrder.Num(), 3))
	{
		TestTrue(TEXT("The tile of the oldest pathfind is built first"), BuildOrder[0] == Older);
		TestTrue(TEXT("Pathfinds of one time are built in arrival order"), BuildOrder[1] == SameTime);
		TestTrue(TEXT("The tile of the newest pathfind is built last"), BuildOrder[2] == Newer);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileWaitLimitTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.WaitLimit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileWaitLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("1"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1073741824"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTileMaxWaitSeconds"), TEXT("2"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	TArray<FIntPoint> Tiles;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index, 0));
		if (!TestTrue(TEXT("A tile outside the window exists"), Fixture.AddTile(Tiles.Last())))
		{
			return false;
		}
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	ResetNavigationPathTileStats();
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1., Tiles));
	TArray<FNavigationTileDebugRecord> Dropped;
	for (const double Time : {1.1, 2.2, 3.3})
	{
		Records.Reset();
		Recorder.Collect(*Fixture.World.NavMesh, {}, Time, Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::PathTileDropped)
			{
				Dropped.Add(Record);
			}
		}
	}

	// One build per second fits two tiles into the two second limit; the other three are dropped when it passes.
	TestEqual(TEXT("Two tiles are built within the wait limit"), FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 2);
	TestEqual(TEXT("The recorder counts the dropped tiles"), FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder), 3);
	TestEqual(TEXT("The perf counters count the dropped tiles"), GetNavigationPathTileStats().TilesDroppedWaiting, int64(3));
	TestEqual(TEXT("Nothing is left pending"), FNavigationInsightsTestAccess::GetPendingPathTileCount(Recorder), 0);
	TestEqual(TEXT("Each dropped tile is traced"), Dropped.Num(), 3);
	const dtNavMesh* const Mesh = Fixture.World.NavMesh->GetRecastMesh();
	const uint64 Mask = Mesh ? static_cast<uint64>(Mesh->decodePolyIdPoly(~dtPolyRef(0))) : 0;
	for (const FNavigationTileDebugRecord& Record : Dropped)
	{
		TestEqual(TEXT("The drop is recorded at the drop time"), Record.TimeStamp, 3.3);
		if (!TestEqual(TEXT("The drop carries its payload and one tile ref"), Record.Data.Num(),
			static_cast<int32>(sizeof(FNavigationPathTileDropPayload) + sizeof(uint64))))
		{
			continue;
		}

		FNavigationPathTileDropPayload Payload;
		FMemory::Memcpy(&Payload, Record.Data.GetData(), sizeof(Payload));
		uint64 Ref = 0;
		FMemory::Memcpy(&Ref, Record.Data.GetData() + sizeof(Payload), sizeof(Ref));
		const dtTileRef* const Expected = Fixture.Refs.Find(FIntPoint(Record.Tile.X, Record.Tile.Y));
		TestEqual(TEXT("The drop names the first request time"), Payload.FirstRequestTime, 1.);
		TestEqual(TEXT("The drop names the last request time"), Payload.LastRequestTime, 1.);
		TestEqual(TEXT("The drop names the wait limit"), Payload.MaxWaitSeconds, 2.);
		TestEqual(TEXT("The drop carries the polygon bits of the navmesh"), Payload.PolyRefMask, Mask);
		TestTrue(TEXT("The drop names the tile ref the pathfind crossed"), Expected && Ref == static_cast<uint64>(*Expected));
		TestEqual(TEXT("A tile ref has no polygon bits"), Ref & Payload.PolyRefMask, uint64(0));
	}

	// A later pathfind over a dropped tile asks again and gets it.
	const FIntPoint Retried = FIntPoint(Dropped.IsEmpty() ? Tiles.Last() : FIntPoint(Dropped[0].Tile.X, Dropped[0].Tile.Y));
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(3.5, {Retried}));
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 3.5, Records);
	TestTrue(TEXT("A dropped tile is captured for a later pathfind"),
		FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Retried));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileWindowStarvationTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.WindowStarvation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileWindowStarvationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	// The smallest byte allowance, so one viewer-window tile fills it on every Collect.
	Scope.Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("3"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1024"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTileBudgetPercent"), TEXT("100"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.PathTilesPerSecond"), TEXT("24"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			if (!TestTrue(TEXT("A viewer-window tile exists"), Fixture.AddTile(Fixture.Viewer + FIntPoint(DeltaX, DeltaY))))
			{
				return false;
			}
		}
	}

	const FIntPoint Far = Fixture.Viewer + FIntPoint(10, 0);
	if (!TestTrue(TEXT("A path tile outside the window exists"), Fixture.AddTile(Far)))
	{
		return false;
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	ResetNavigationPathTileStats();
	EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1., {Far}));
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	TestTrue(TEXT("The window pass saturated its byte allowance"), GetNavigationPathTileStats().BlockedByWindow > 0);
	TestEqual(TEXT("A saturated window pass still builds one pending path tile"),
		FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder), 1);
	TestTrue(TEXT("The path tile is pinned even under window saturation"),
		FNavigationInsightsTestAccess::IsPathTilePinned(Recorder, Far));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationReversedLinkTileTest,
	"System.Navigation.Insights.Rewind.Polygons.Tiles.ReversedOneWayLink",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationReversedLinkTileTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated link test is skipped."));

		return true;
	}

	Private::FPathTileTestScope Scope;
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	dtNavMesh* const Mesh = Fixture.World.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("The Detour mesh exists"), Mesh))
	{
		return false;
	}

	// Two separate triangles; the link runs between points inside them. A0 is in the first triangle and B0 in the second.
	const unsigned short Vertices[] = {0, 0, 0, 4, 0, 0, 0, 0, 4, 6, 0, 6, 10, 0, 6, 6, 0, 10};
	const unsigned short Polygons[] = {0, 1, 2, 0xffff, 0xffff, 0xffff, 3, 4, 5, 0xffff, 0xffff, 0xffff};
	const unsigned short Flags[] = {1, 1};
	const unsigned char Areas[] = {1, 1};
	dtOffMeshLinkCreateParams Link = {};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const dtReal Origin = Mesh->m_params.orig[Axis];
		Link.vertsA0[Axis] = Origin + (Axis == 1 ? 0. : 1.);
		Link.vertsB0[Axis] = Origin + (Axis == 1 ? 0. : 7.);
	}

	Link.snapRadius = 3.;
	Link.snapHeight = 5.;
	Link.userID = 77;
	Link.polyFlag = 1;
	Link.area = 1;
	Link.type = DT_OFFMESH_CON_POINT | DT_OFFMESH_CON_REVERSED;
	dtNavMeshCreateParams Params = {};
	Params.verts = Vertices;
	Params.vertCount = 6;
	Params.polys = Polygons;
	Params.polyFlags = Flags;
	Params.polyAreas = Areas;
	Params.polyCount = 2;
	Params.nvp = 3;
	Params.offMeshCons = &Link;
	Params.offMeshConCount = 1;
	Params.tileX = Fixture.Viewer.X;
	Params.tileY = Fixture.Viewer.Y;
	Params.cs = 1.;
	Params.ch = 1.;
	Params.walkableHeight = 2.;
	Params.walkableRadius = 1.;
	Params.walkableClimb = 1.;
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		Params.bmin[Axis] = Mesh->m_params.orig[Axis];
		Params.bmax[Axis] = Params.bmin[Axis] + 10.;
	}

	unsigned char* Data = nullptr;
	int DataSize = 0;
	dtTileRef TileRef = 0;
	if (!TestTrue(TEXT("The tile with a reversed one-way link builds"), dtCreateNavMeshData(&Params, &Data, &DataSize)))
	{
		return false;
	}

	if (!TestTrue(TEXT("The tile is added"), dtStatusSucceed(Mesh->addTile(Data, DataSize, DT_TILE_FREE_DATA, 0, &TileRef))))
	{
		dtFree(Data, DT_ALLOC_PERM_TILE_DATA);

		return false;
	}

	const dtMeshTile* const Tile = Mesh->getTileByRef(TileRef);
	if (!TestNotNull(TEXT("The tile is live"), Tile) || Tile == nullptr)
	{
		return false;
	}

	if (!TestTrue(TEXT("The tile has one reversed link"),
		Tile->header->offMeshConCount == 1 && Tile->offMeshCons[0].getIsReversed()))
	{
		return false;
	}

	// Detour traversal: the ground polygon whose link into the link polygon is not a backtracker is where the link is entered.
	const dtPolyRef LinkRef = Mesh->getPolyRefBase(Tile) | static_cast<dtPolyRef>(Tile->offMeshCons[0].poly);
	dtPolyRef EntryRef = 0;
	for (int32 PolygonIndex = 0; PolygonIndex < Tile->header->offMeshBase; ++PolygonIndex)
	{
		for (uint32 LinkIndex = Tile->polys[PolygonIndex].firstLink; LinkIndex != DT_NULL_LINK;)
		{
			const dtLink& Neighbor = Mesh->getLink(Tile, LinkIndex);
			if (Neighbor.ref == LinkRef && !(Neighbor.side & DT_LINK_FLAG_OFFMESH_CON_BACKTRACKER))
			{
				EntryRef = Mesh->getPolyRefBase(Tile) | static_cast<dtPolyRef>(PolygonIndex);
			}

			LinkIndex = Neighbor.next;
		}
	}

	dtReal TraversalStart[3] = {};
	dtReal TraversalEnd[3] = {};
	if (!TestTrue(TEXT("One ground polygon enters the one-way link"), EntryRef != 0)
		|| !TestTrue(TEXT("Detour resolves the traversal of the link"),
			dtStatusSucceed(Mesh->getOffMeshConnectionPolyEndPoints(EntryRef, LinkRef, nullptr, TraversalStart, TraversalEnd))))
	{
		return false;
	}

	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	const FNavigationTileDebugRecord* Snapshot = nullptr;
	for (int32 Step = 0; Step < 6 && !Snapshot; ++Step)
	{
		Recorder.Collect(*Fixture.World.NavMesh, {}, 1. + Step * 0.1, Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::TileSnapshot && Record.Tile.X == Fixture.Viewer.X
				&& Record.Tile.Y == Fixture.Viewer.Y)
			{
				Snapshot = &Record;
			}
		}
	}

	// The payload starts with an 88-byte header, then the link ids, then the link start and end positions as doubles.
	constexpr int32 PayloadHeaderBytes = 88;
	constexpr int32 LinkStartOffset = PayloadHeaderBytes + sizeof(uint64);
	if (!TestNotNull(TEXT("The window captures the tile with the link"), Snapshot)
		|| !TestTrue(TEXT("The snapshot carries the link positions"),
			Snapshot->Data.Num() >= LinkStartOffset + static_cast<int32>(6 * sizeof(double))))
	{
		return false;
	}

	double Positions[6] = {};
	FMemory::Memcpy(Positions, Snapshot->Data.GetData() + LinkStartOffset, sizeof(Positions));
	const FVector RecordedStart(Positions[0], Positions[1], Positions[2]);
	const FVector RecordedEnd(Positions[3], Positions[4], Positions[5]);
	const FVector ExpectedStart = Recast2UnrealPoint(TraversalStart);
	const FVector ExpectedEnd = Recast2UnrealPoint(TraversalEnd);
	TestTrue(TEXT("A reversed one-way link records its start where Detour enters it"), RecordedStart.Equals(ExpectedStart, 0.01));
	TestTrue(TEXT("A reversed one-way link records its end where Detour leaves it"), RecordedEnd.Equals(ExpectedEnd, 0.01));
	TestFalse(TEXT("The recorded ends are two different points"), RecordedStart.Equals(RecordedEnd, 1.));

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationPathTileLoadTest,
	"System.Navigation.Insights.Rewind.Polygons.PathTiles.Load",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationPathTileLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated path tile test is skipped."));

		return true;
	}

	// Thread safety: query threads enqueue while the queue stays bounded.
	{
		Private::FPathTileTestScope Scope;
		Private::FPathTileFixture Fixture;
		if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
		{
			return false;
		}

		const FIntPoint Far = Fixture.Viewer + FIntPoint(10, 0);
		if (!TestTrue(TEXT("The far tile exists"), Fixture.AddTile(Far)))
		{
			return false;
		}

		ParallelFor(4, [&Fixture, Far](int32 ThreadIndex)
		{
			for (int32 Index = 0; Index < 100; ++Index)
			{
				EnqueueNavigationPathTileRequest(Fixture.MakeRequest(1. + ThreadIndex, {Far}));
			}
		});
		TestEqual(TEXT("Concurrent requests for one tile merge into one entry"), FNavigationInsightsTestAccess::GetPathTileRequestCount(), 1);
	}

	for (const int32 TileCount : {40, 400})
	{
		Private::FPathTileTestScope Scope;
		Private::FPathTileFixture Fixture;
		if (!TestTrue(TEXT("The path tile fixture creates a navmesh"), Fixture.Initialize()))
		{
			return false;
		}

		TArray<FIntPoint> Tiles;
		for (int32 Index = 0; Index < TileCount; ++Index)
		{
			Tiles.Add(Fixture.Viewer + FIntPoint(10 + Index % 20, Index / 20));
			if (!TestTrue(TEXT("A tile exists"), Fixture.AddTile(Tiles.Last())))
			{
				return false;
			}
		}

		FRandomStream Random(7);
		FNavigationTileDebugRecorder Recorder;
		TArray<FNavigationTileDebugRecord> Records;
		Recorder.Collect(*Fixture.World.NavMesh, {}, 0., Records);
		int32 RecordCount = 0;
		int32 MaximumPerCollect = 0;
		double CollectSeconds = 0.;
		int32 Collects = 0;
		for (int32 Step = 1; Step <= 200; ++Step)
		{
			const double Time = Step * 0.05;
			if (Step % 20 == 0 || Step % 20 == 10)
			{
				for (int32 Pathfind = 0; Pathfind < 25; ++Pathfind)
				{
					TArray<FIntPoint> Route;
					for (int32 Index = 0; Index < 8; ++Index)
					{
						Route.AddUnique(Tiles[Random.RandHelper(Tiles.Num())]);
					}

					EnqueueNavigationPathTileRequest(Fixture.MakeRequest(Time, Route));
				}
			}

			Records.Reset();
			const double Start = FPlatformTime::Seconds();
			Recorder.Collect(*Fixture.World.NavMesh, {}, Time, Records);
			CollectSeconds += FPlatformTime::Seconds() - Start;
			++Collects;
			RecordCount += Records.Num();
			MaximumPerCollect = FMath::Max(MaximumPerCollect, Private::CountPathSnapshots(Records));
		}

		const int32 Builds = FNavigationInsightsTestAccess::GetPathTileBuilds(Recorder);
		const uint64 Bytes = FNavigationInsightsTestAccess::GetPathTileBytes(Recorder);
		AddInfo(FString::Printf(TEXT("PathTiles load, %d tiles: 500 pathfinds/10 s, %d builds, %llu bytes, %d records, %d dropped, %.1f us per collect"),
			TileCount, Builds, Bytes, RecordCount, FNavigationInsightsTestAccess::GetPathTilesDropped(Recorder), CollectSeconds / FMath::Max(Collects, 1) * 1.e6));
		TestTrue(TEXT("Builds stay inside the per-second limit"), Builds <= 8 * 10 + 8);
		TestTrue(TEXT("At most two path tiles are built per collect"), MaximumPerCollect <= 2);
		TestTrue(TEXT("Pinned tiles never exceed the tiles that exist"), FNavigationInsightsTestAccess::GetPinnedPathTileCount(Recorder) <= TileCount);
	}

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationBotPlayersAsViewersTest,
	"System.Navigation.Insights.Runtime.Viewers.IncludeBotPlayersAsViewersOption",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationBotPlayersAsViewersTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated bot viewer test is skipped."));
		return true;
	}

	IConsoleVariable* const IncludeBotsVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.IncludeBotPlayersAsViewers"));
	IConsoleVariable* const WindowVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles"));
	if (!TestNotNull(TEXT("IncludeBotPlayersAsViewers CVar exists"), IncludeBotsVar)
		|| !TestNotNull(TEXT("WindowTiles CVar exists"), WindowVar))
	{
		return false;
	}

	if ((IncludeBotsVar->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("IncludeBotPlayersAsViewers defaults to 0 (off)"), IncludeBotsVar->GetInt(), 0);
	}
	const int32 PreviousIncludeBots = IncludeBotsVar->GetInt();
	const int32 PreviousWindow = WindowVar->GetInt();
	ON_SCOPE_EXIT
	{
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		IncludeBotsVar->SetWithCurrentPriority(PreviousIncludeBots);
		WindowVar->SetWithCurrentPriority(PreviousWindow);
	};
	IncludeBotsVar->SetWithCurrentPriority(0);
	WindowVar->SetWithCurrentPriority(3);

	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The bot viewer fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The bot viewer fixture creates Detour storage"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	UWorld* const World = Fixture.World;
	ARecastNavMesh* const NavMesh = Fixture.NavMesh;
	World->ViewLocationsRenderedLastFrame.Reset();

	// 1. Real human PlayerController.
	APlayerController* const HumanController = World->SpawnActor<APlayerController>();
	APawn* const HumanPawn = World->SpawnActor<APawn>(FVector(100., 100., 0.), FRotator::ZeroRotator);
	APlayerState* const HumanState = World->SpawnActor<APlayerState>();
	if (!TestNotNull(TEXT("Spawned human controller"), HumanController)
		|| !TestNotNull(TEXT("Spawned human pawn"), HumanPawn)
		|| !TestNotNull(TEXT("Spawned human player state"), HumanState))
	{
		return false;
	}
	World->AddController(HumanController);
	HumanState->SetPlayerName(TEXT("HumanPlayer"));
	HumanState->SetIsABot(false);
	HumanController->PlayerState = HumanState;
	HumanController->Possess(HumanPawn);
	TRACE_OBJECT(HumanController);
	const uint64 HumanViewerId = FObjectTrace::GetObjectId(HumanController);

	// 2. Bot-controlled pawn: non-PlayerController with a PlayerState where IsABot() == true.
	// Resolve AIController dynamically so NavigationInsightsRuntime stays free of an AIModule link dependency.
	UClass* const AiControllerClass = FindObject<UClass>(nullptr, TEXT("/Script/AIModule.AIController"));
	if (!TestNotNull(TEXT("AIController class is loaded"), AiControllerClass))
	{
		return false;
	}
	const auto SpawnTestController = [World, AiControllerClass]() -> AController*
	{
		AController* const Controller = World->SpawnActor<AController>(AiControllerClass);
		if (Controller)
		{
			World->AddController(Controller);
		}
		return Controller;
	};
	AController* const BotController = SpawnTestController();
	APawn* const BotPawn = World->SpawnActor<APawn>(FVector(500., 100., 0.), FRotator::ZeroRotator);
	APlayerState* const BotState = World->SpawnActor<APlayerState>();
	if (!TestNotNull(TEXT("Spawned bot controller"), BotController)
		|| !TestNotNull(TEXT("Spawned bot pawn"), BotPawn)
		|| !TestNotNull(TEXT("Spawned bot player state"), BotState))
	{
		return false;
	}
	BotState->SetPlayerName(TEXT("PlayerBot01"));
	BotState->SetIsABot(true);
	BotController->PlayerState = BotState;
	BotController->Possess(BotPawn);
	TRACE_OBJECT(BotController);
	const uint64 BotViewerId = FObjectTrace::GetObjectId(BotController);

	// 3. Non-bot AI controller without a PlayerState (e.g. wildlife/NPC) must never be a viewer.
	AController* const PlainAiController = SpawnTestController();
	APawn* const PlainAiPawn = World->SpawnActor<APawn>(FVector(900., 100., 0.), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("Spawned plain AI controller"), PlainAiController)
		|| !TestNotNull(TEXT("Spawned plain AI pawn"), PlainAiPawn))
	{
		return false;
	}
	PlainAiController->Possess(PlainAiPawn);
	TRACE_OBJECT(PlainAiController);
	const uint64 PlainAiViewerId = FObjectTrace::GetObjectId(PlainAiController);

	// 4. Bot controller without a possessed pawn is not a viewer.
	AController* const UnpossessedBot = SpawnTestController();
	APlayerState* const UnpossessedBotState = World->SpawnActor<APlayerState>();
	if (!TestNotNull(TEXT("Spawned unpossessed bot controller"), UnpossessedBot)
		|| !TestNotNull(TEXT("Spawned unpossessed bot player state"), UnpossessedBotState))
	{
		return false;
	}
	UnpossessedBotState->SetIsABot(true);
	UnpossessedBot->PlayerState = UnpossessedBotState;
	TRACE_OBJECT(UnpossessedBot);
	const uint64 UnpossessedBotId = FObjectTrace::GetObjectId(UnpossessedBot);

	if (!TestTrue(TEXT("Enable NavigationTiles channel"), UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	const auto CollectWindows = [](FNavigationTileDebugRecorder& Recorder, ARecastNavMesh& Mesh, double Time,
		TMap<uint64, FNavigationViewerWindowDebugData>& OutWindows,
		TMap<uint64, FNavigationViewerSource>& OutSources)
	{
		OutWindows.Reset();
		OutSources.Reset();
		TArray<FNavigationTileDebugRecord> Records;
		Recorder.Collect(Mesh, {}, Time, Records);
		for (const FNavigationTileDebugRecord& Record : Records)
		{
			if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow
				&& Record.Data.Num() == static_cast<int32>(sizeof(FNavigationViewerWindowDebugData)))
			{
				FNavigationViewerWindowDebugData WindowData;
				FMemory::Memcpy(&WindowData, Record.Data.GetData(), sizeof(WindowData));
				OutWindows.Add(WindowData.ViewerId, WindowData);
				OutSources.Add(WindowData.ViewerId, Record.ViewerSource);
			}
		}
		Private::CommitDeliveries(Records);
	};

	FNavigationTileDebugRecorder Recorder;
	TMap<uint64, FNavigationViewerWindowDebugData> Windows;
	TMap<uint64, FNavigationViewerSource> Sources;

	// Default (CVar = 0): only the real human player is a viewer.
	CollectWindows(Recorder, *NavMesh, 10., Windows, Sources);
	TestTrue(TEXT("Human player is a viewer when bot option is off"), Windows.Contains(HumanViewerId) && Windows[HumanViewerId].bActive);
	TestFalse(TEXT("Bot player is not a viewer when bot option is off"), Windows.Contains(BotViewerId));
	TestFalse(TEXT("Non-bot AI without PlayerState is not a viewer when bot option is off"), Windows.Contains(PlainAiViewerId));
	TestFalse(TEXT("Unpossessed bot is not a viewer when bot option is off"), Windows.Contains(UnpossessedBotId));

	// Toggle on at runtime (CVar = 1): bot with pawn and IsABot() PlayerState becomes an active Player viewer.
	IncludeBotsVar->SetWithCurrentPriority(1);
	CollectWindows(Recorder, *NavMesh, 11., Windows, Sources);
	if (TestTrue(TEXT("Bot player becomes an active viewer when option is enabled at runtime"),
		Windows.Contains(BotViewerId) && Windows[BotViewerId].bActive))
	{
		TestEqual(TEXT("Bot player uses the Player viewer kind"), Sources[BotViewerId].Kind, ENavigationViewerKind::Player);
		TestEqual(TEXT("Bot player keeps its PlayerState display name"), Sources[BotViewerId].DisplayName, FString(TEXT("PlayerBot01")));
	}
	TestFalse(TEXT("Non-bot AI without PlayerState is still never a viewer when option is on"), Windows.Contains(PlainAiViewerId));
	TestFalse(TEXT("Unpossessed bot is still not a viewer when option is on"), Windows.Contains(UnpossessedBotId));

	// Toggle off at runtime (CVar = 0): bot viewer window closes cleanly.
	IncludeBotsVar->SetWithCurrentPriority(0);
	CollectWindows(Recorder, *NavMesh, 12., Windows, Sources);
	TestTrue(TEXT("Disabling the option at runtime closes the bot viewer window"),
		Windows.Contains(BotViewerId) && !Windows[BotViewerId].bActive);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationOverlappingViewersReservationTest,
	"System.Navigation.Insights.Runtime.Viewers.OverlappingViewerClusterBoundsReservation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FNavigationOverlappingViewersReservationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated overlapping viewers test is skipped."));
		return true;
	}

	IConsoleVariable* const WindowVar =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ai.debug.nav.Tiles.WindowTiles"));
	if (!TestNotNull(TEXT("WindowTiles CVar exists"), WindowVar))
	{
		return false;
	}

	const int32 PreviousWindow = WindowVar->GetInt();
	ON_SCOPE_EXIT
	{
		UE::Trace::ToggleChannel(TEXT("NavigationTiles"), false);
		WindowVar->Set(PreviousWindow, ECVF_SetByCode);
	};

	Private::FRecordingTestWorld Fixture;
	if (!TestTrue(TEXT("The overlapping viewers fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	Private::FViewerWindowTestGenerator Generator(*Fixture.NavMesh);
	Generator.Init();
	if (!TestTrue(TEXT("The overlapping viewers fixture creates Detour storage"), Generator.ConstructTiledNavMesh()))
	{
		return false;
	}

	UWorld* const World = Fixture.World;
	ARecastNavMesh* const NavMesh = Fixture.NavMesh;
	const dtNavMesh* const DetourMesh = NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("Detour mesh exists"), DetourMesh))
	{
		return false;
	}

	const double TileWidth = static_cast<double>(DetourMesh->m_params.tileWidth);
	const double TileHeight = static_cast<double>(DetourMesh->m_params.tileHeight);
	const FVector Origin(
		static_cast<double>(-DetourMesh->m_params.orig[0]),
		static_cast<double>(-DetourMesh->m_params.orig[2]),
		static_cast<double>(DetourMesh->m_params.orig[1]));

	// Build a 10x10 cluster of 100 distinct tile centers with Window=63:
	// Naive per-window sum = 100 * 63 * 63 = 396,900; union bounding box = (9 + 63) * (9 + 63) = 5,184.
	World->ViewLocationsRenderedLastFrame.Reset(100);
	TSet<FIntPoint> UniqueCenters;
	for (int32 TileY = 0; TileY < 10; ++TileY)
	{
		for (int32 TileX = 0; TileX < 10; ++TileX)
		{
			const FVector Location = Origin - FVector((TileX + 0.5) * TileWidth, (TileY + 0.5) * TileHeight, 0.);
			World->ViewLocationsRenderedLastFrame.Add(Location);
			int32 ProjectedX = 0;
			int32 ProjectedY = 0;
			if (NavMesh->GetNavMeshTileXY(Location, ProjectedX, ProjectedY))
			{
				UniqueCenters.Add(FIntPoint(ProjectedX, ProjectedY));
			}
		}
	}
	TestEqual(TEXT("Cluster spans 100 distinct tile centers"), UniqueCenters.Num(), 100);

	if (!TestTrue(TEXT("Enable NavigationTiles channel"), UE::Trace::ToggleChannel(TEXT("NavigationTiles"), true)))
	{
		return false;
	}

	WindowVar->Set(63, ECVF_SetByCode);
	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*NavMesh, {}, 10., Records);

	// Expected union is 72x72 = 5,184 coordinates (and all 100 viewer windows emitted).
	int32 ActiveWindows = 0;
	for (const FNavigationTileDebugRecord& Record : Records)
	{
		if (Record.Kind == ENavigationTileDebugRecordKind::ViewerWindow)
		{
			++ActiveWindows;
		}
	}
	TestEqual(TEXT("All 100 clustered viewers emit viewer window records"), ActiveWindows, 100);
	// All 5,184 union coordinates are queued (64 visited on first Collect, remaining 5,120 stay queued for retry).
	const int32 VisitsFirstPass = FNavigationInsightsTestAccess::GetCoordinateVisits(Recorder);
	const int32 RemainingRetry = FNavigationInsightsTestAccess::GetRetryCoordinateCount(Recorder);
	TestEqual(TEXT("Union of 10x10 cluster with Window 63 has exact 5,184 coordinates"),
		VisitsFirstPass + RemainingRetry, 72 * 72);

	// Unbounded 396,900-entry TSet would allocate > 6 MB; bounding-box cap keeps total recorder storage well under 2 MB.
	const uint64 ClusteredAllocatedBytes = FNavigationInsightsTestAccess::GetAllocatedSize(Recorder);
	TestTrue(FString::Printf(TEXT("Clustered recorder allocation (%llu B) stays bounded instead of reserving 396,900 slots"),
		ClusteredAllocatedBytes), ClusteredAllocatedBytes < 2ull * 1024ull * 1024ull);

	// Shrink back down to 1 viewer with Window=1 and verify reused sets release oversized capacity across scans.
	WindowVar->Set(1, ECVF_SetByCode);
	World->ViewLocationsRenderedLastFrame.SetNum(1);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 11., Records);
	Records.Reset();
	Recorder.Collect(*NavMesh, {}, 12., Records);
	const uint64 ShrunkAllocatedBytes = FNavigationInsightsTestAccess::GetAllocatedSize(Recorder);
	TestTrue(FString::Printf(TEXT("Shrunk recorder allocation (%llu B) drops well below clustered peak (%llu B)"),
		ShrunkAllocatedBytes, ClusteredAllocatedBytes), ShrunkAllocatedBytes < ClusteredAllocatedBytes / 2);

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavigationWindowTileStatsTest,
	"System.Navigation.Insights.Runtime.Viewers.WindowTilePerfCounters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavigationWindowTileStatsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	if (IsNavigationInsightsActive() || IsNavigationTileDebugEnabled())
	{
		AddInfo(TEXT("Active recording owns polygon collection; the isolated window stats test is skipped."));
		return true;
	}

	Private::FPathTileTestScope Scope;
	Scope.Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("1"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1048576"));
	Private::FPathTileFixture Fixture;
	if (!TestTrue(TEXT("The fixture creates a navmesh"), Fixture.Initialize()))
	{
		return false;
	}

	if (!TestTrue(TEXT("The fixture adds a tile at the viewer coordinate"), Fixture.AddTile(Fixture.Viewer)))
	{
		return false;
	}

	// 1. Capture + bytes + queue peak + reset.
	ResetNavigationWindowTileStats();
	FNavigationTileDebugRecorder Recorder;
	TArray<FNavigationTileDebugRecord> Records;
	Recorder.Collect(*Fixture.World.NavMesh, {}, 1., Records);
	FNavigationWindowTileStats Stats = GetNavigationWindowTileStats();
	TestTrue(TEXT("Window tile capture increments TilesCaptured"), Stats.TilesCaptured >= 1);
	TestTrue(TEXT("Window tile capture increments BytesCaptured"), Stats.BytesCaptured > 0);
	TestTrue(TEXT("QueuePeak records the peak coordinate queue length"), Stats.QueuePeak >= 1);
	TestEqual(TEXT("QueueLength is zero after draining the single tile"), Stats.QueueLength, int64(0));

	// 2. Stopped by byte limit (BytesPerSecond = 1024, schedule 2 tiles with data > 0, or 1-byte cap via clamped min).
	// Schedule 70 coordinates to trigger the 64-coordinate limit, and move viewer to trigger RemovedOutsideWindow.
	ResetNavigationWindowTileStats();
	Scope.Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("11")); // 121 coordinates > 64 limit
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 2., Records);
	Stats = GetNavigationWindowTileStats();
	TestTrue(TEXT("11x11 window triggers the 64-coordinate pass limit"), Stats.StoppedByCoordinateLimit >= 1);
	TestTrue(TEXT("Remaining coordinates stay in QueueLength"), Stats.QueueLength > 0);
	TestTrue(TEXT("QueuePeak reflects the 11x11 window"), Stats.QueuePeak >= 65);

	// Move viewer far away while coordinates are still queued -> RemovedOutsideWindow increments.
	const dtNavMesh* const Mesh = Fixture.World.NavMesh->GetRecastMesh();
	const FVector FarLocation(-Mesh->m_params.orig[0] + 100000., -Mesh->m_params.orig[2] + 100000., Mesh->m_params.orig[1]);
	Fixture.World.World->ViewLocationsRenderedLastFrame = {FarLocation};
	Scope.Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("1"));
	Records.Reset();
	Recorder.Collect(*Fixture.World.NavMesh, {}, 3., Records);
	Stats = GetNavigationWindowTileStats();
	TestTrue(TEXT("Moving the viewer drops queued coordinates outside the new window"), Stats.RemovedOutsideWindow > 0);

	// 3. Stopped by byte limit: set BytesPerSecond to minimum (1024) and add 4 tiles around viewer.
	ResetNavigationWindowTileStats();
	Fixture.World.World->ViewLocationsRenderedLastFrame = {
		FVector(-Mesh->m_params.orig[0] - 1., -Mesh->m_params.orig[2] - 1., Mesh->m_params.orig[1])};
	Scope.Set(TEXT("ai.debug.nav.Tiles.WindowTiles"), TEXT("5"));
	Scope.Set(TEXT("ai.debug.nav.Tiles.BytesPerSecond"), TEXT("1024"));
	for (int32 Dx = -2; Dx <= 2; ++Dx)
	{
		for (int32 Dy = -2; Dy <= 2; ++Dy)
		{
			const FIntPoint Coord = Fixture.Viewer + FIntPoint(Dx, Dy);
			if (!Fixture.Refs.Contains(Coord))
			{
				Fixture.AddTile(Coord);
			}
		}
	}
	FNavigationTileDebugRecorder ByteLimitedRecorder;
	Records.Reset();
	ByteLimitedRecorder.Collect(*Fixture.World.NavMesh, {}, 4., Records);
	Stats = GetNavigationWindowTileStats();
	TestTrue(TEXT("Tight BytesPerSecond stops the staging pass by byte limit"), Stats.StoppedByByteLimit >= 1);

	// 4. ResetNavigationPathTileStats also resets window tile stats, and destroying a pre-reset recorder never makes QueueLength negative (BugHawk 970974/970982).
	ResetNavigationPathTileStats();
	Stats = GetNavigationWindowTileStats();
	TestEqual(TEXT("ResetNavigationPathTileStats zeros TilesCaptured"), Stats.TilesCaptured, int64(0));
	TestEqual(TEXT("ResetNavigationPathTileStats zeros StoppedByByteLimit"), Stats.StoppedByByteLimit, int64(0));
	TestEqual(TEXT("ResetNavigationPathTileStats zeros RemovedOutsideWindow"), Stats.RemovedOutsideWindow, int64(0));
	{
		FNavigationTileDebugRecorder PreResetRecorder;
		Records.Reset();
		PreResetRecorder.Collect(*Fixture.World.NavMesh, {}, 5., Records);
		ResetNavigationWindowTileStats();
	}
	TestTrue(TEXT("Destroying a recorder after stats reset never produces a negative QueueLength"),
		GetNavigationWindowTileStats().QueueLength >= 0);

	return !HasAnyErrors();
}

#endif
