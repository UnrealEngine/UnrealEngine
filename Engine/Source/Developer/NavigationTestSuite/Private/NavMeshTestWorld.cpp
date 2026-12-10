// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Detour/DetourNavMesh.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavigationData.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/UObjectIterator.h"
#include "Misc/ConfigCacheIni.h"
#include "ActorFactories/ActorFactory.h"
#include "Builders/CubeBuilder.h"
#include "Editor.h"
#include "Misc/Crc.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::Navigation::NavMeshTestUtils
{

FNavMeshTestEnvironment::~FNavMeshTestEnvironment()
{
	for (int32 i = SavedConfigValues.Num() - 1; i >= 0; --i)
	{
		const FSavedConfigEntry& Entry = SavedConfigValues[i];
		if (!Entry.bExisted)
		{
			GConfig->RemoveKey(*Entry.Section, *Entry.Key, GEngineIni);
		}
		else
		{
			GConfig->SetString(*Entry.Section, *Entry.Key, *Entry.OldValue, GEngineIni);
		}
	}
}

void FNavMeshTestEnvironment::SaveAndSetConfig(const FString& Section, const FString& Key, const FString& NewValue)
{
	FString OldValue;
	const bool bExisted = GConfig->GetString(*Section, *Key, OldValue, GEngineIni);
	SavedConfigValues.Add({ Section, Key, OldValue, bExisted });
	GConfig->SetString(*Section, *Key, *NewValue, GEngineIni);
}

TArray<FString> FNavMeshTestEnvironment::ReadSetConfigValues() const
{
	TArray<FString> CurrentValues;
	CurrentValues.Reserve(SavedConfigValues.Num());
	for (const FSavedConfigEntry& Entry : SavedConfigValues)
	{
		// GetArray also reads keys with several values, such as SupportedAgents.
		TArray<FString> Values;
		GConfig->GetArray(*Entry.Section, *Entry.Key, Values, GEngineIni);
		CurrentValues.Add(FString::Join(Values, TEXT("\n")));
	}
	return CurrentValues;
}

bool FNavMeshTestEnvironment::SpawnTestGeometry(FAutomationTestBase& Test)
{
	return SpawnNavMeshBounds(Test) && SpawnFloor(Test) && SpawnObstacles(Test);
}

bool FNavMeshTestEnvironment::SpawnNavMeshBounds(FAutomationTestBase& Test)
{
	// NavMeshBoundsVolume defines the generation area.
	constexpr double BoundsHeightUU = 400.;
	const FVector BoundsSizeUU(FloorHalfExtent.X * 2., FloorHalfExtent.Y * 2., BoundsHeightUU);
	return SpawnBoundsVolume(Test, FVector::ZeroVector, BoundsSizeUU) != nullptr;
}

ANavMeshBoundsVolume* FNavMeshTestEnvironment::SpawnBoundsVolume(FAutomationTestBase& Test, const FVector& Center, const FVector& SizeUU)
{
	ANavMeshBoundsVolume* BoundsVolume = World->SpawnActor<ANavMeshBoundsVolume>(Center, FRotator::ZeroRotator);
	if (!BoundsVolume)
	{
		Test.AddError(TEXT("Failed to spawn ANavMeshBoundsVolume"));
		return nullptr;
	}

	UCubeBuilder* CubeBuilder = NewObject<UCubeBuilder>();
	CubeBuilder->X = static_cast<float>(SizeUU.X);
	CubeBuilder->Y = static_cast<float>(SizeUU.Y);
	CubeBuilder->Z = static_cast<float>(SizeUU.Z);
	UActorFactory::CreateBrushForVolumeActor(BoundsVolume, CubeBuilder);
	return BoundsVolume;
}

AActor* FNavMeshTestEnvironment::SpawnActorInvoker(FAutomationTestBase& Test, const FVector& Location, const float GenerationRadiusUU
	, const float RemovalRadiusUU)
{
	AActor* ActorInvoker = World->SpawnActor<AActor>();
	if (!ActorInvoker)
	{
		Test.AddError(TEXT("Failed to spawn the invoker actor"));
		return nullptr;
	}

	USceneComponent* ActorInvokerRoot = NewObject<USceneComponent>(ActorInvoker, TEXT("Root"));
	ActorInvoker->SetRootComponent(ActorInvokerRoot);
	ActorInvokerRoot->RegisterComponent();
	ActorInvoker->SetActorLocation(Location);
	UNavigationSystemV1::RegisterNavigationInvoker(*ActorInvoker, GenerationRadiusUU, RemovalRadiusUU);
	return ActorInvoker;
}

bool FNavMeshTestEnvironment::SpawnFloor(FAutomationTestBase& Test)
{
	// Flat floor.
	AActor* FloorActor = World->SpawnActor<AActor>();
	if (!FloorActor)
	{
		Test.AddError(TEXT("Failed to spawn floor actor"));
		return false;
	}

	UBoxComponent* Floor = NewObject<UBoxComponent>(FloorActor, TEXT("FloorBox"));
	Floor->SetBoxExtent(FloorHalfExtent);
	Floor->SetWorldLocation(FVector::ZeroVector);
	Floor->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	Floor->SetMobility(EComponentMobility::Static);
	FloorActor->SetRootComponent(Floor);
	Floor->RegisterComponent();
	return true;
}

bool FNavMeshTestEnvironment::SpawnObstacles(FAutomationTestBase& Test)
{
	// Box obstacles.
	struct FObstacleDefinition
	{
		FVector Location;
		FRotator Rotation;
		FVector HalfExtent;
	};

	const FObstacleDefinition Obstacles[] =
	{
		{ FVector( 800.f,  800.f, 80.f), FRotator(0.f, 25.f, 0.f), FVector(200.f, 200.f, 80.f) },
		{ FVector(-900.f,  700.f, 80.f), FRotator(0.f, 50.f, 0.f), FVector(250.f, 150.f, 80.f) },
		{ FVector( 600.f, -900.f, 80.f), FRotator(0.f, 70.f, 0.f), FVector(180.f, 250.f, 80.f) },
		{ FVector(-700.f, -600.f, 80.f), FRotator(0.f, 15.f, 0.f), FVector(220.f, 180.f, 80.f) },
		{ FVector(1200.f,  400.f, 80.f), FRotator(0.f, 40.f, 0.f), FVector(300.f, 120.f, 80.f) },
	};

	for (const FObstacleDefinition& Definition : Obstacles)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		if (!Actor)
		{
			Test.AddError(TEXT("Failed to spawn box obstacle actor"));
			return false;
		}

		UBoxComponent* Box = NewObject<UBoxComponent>(Actor, NAME_None);
		Box->SetBoxExtent(Definition.HalfExtent);
		Box->SetWorldLocationAndRotation(Definition.Location, Definition.Rotation);
		Box->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Box->SetMobility(EComponentMobility::Static);
		Actor->SetRootComponent(Box);
		Box->RegisterComponent();
	}

	// Capsule obstacles.
	struct FCylinderDefinition
	{
		FVector Location;
		float Radius;
		float HalfHeight;
	};

	const FCylinderDefinition Cylinders[] =
	{
		{ FVector( 400.f,  600.f, 100.f), 120.f, 100.f },
		{ FVector(-500.f, -900.f,  60.f),  80.f,  60.f },
		{ FVector(1000.f, -500.f, 150.f), 200.f, 150.f },
		{ FVector(-1200.f, 300.f,  80.f), 100.f,  80.f },
		{ FVector( 300.f,-1300.f, 120.f), 150.f, 120.f },
	};

	for (const FCylinderDefinition& Definition : Cylinders)
	{
		AActor* Actor = World->SpawnActor<AActor>();
		if (!Actor)
		{
			Test.AddError(TEXT("Failed to spawn capsule obstacle actor"));
			return false;
		}

		UCapsuleComponent* Cap = NewObject<UCapsuleComponent>(Actor, NAME_None);
		Cap->SetCapsuleSize(Definition.Radius, Definition.HalfHeight);
		Cap->SetWorldLocation(Definition.Location);
		Cap->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Cap->SetMobility(EComponentMobility::Static);
		Actor->SetRootComponent(Cap);
		Cap->RegisterComponent();
	}

	return true;
}

bool FNavMeshTestEnvironment::Setup(FAutomationTestBase& Test)
{
	const FString NavSysSection = TEXT("/Script/NavigationSystem.NavigationSystemV1");
	const FString NavMeshSection = TEXT("/Script/NavigationSystem.RecastNavMesh");
	SaveAndSetConfig(NavSysSection, TEXT("DefaultAgentName"), TEXT("Default"));
	SaveAndSetConfig(NavSysSection, TEXT("bAllowClientSideNavigation"), TEXT("true"));
	SaveAndSetConfig(NavSysSection, TEXT("SupportedAgents"),
		TEXT("(Name=\"Default\",Color=(R=38,G=75,B=0,A=164),DefaultQueryExtent=(X=50,Y=50,Z=250),")
		TEXT("NavDataClass=/Script/NavigationSystem.RecastNavMesh,AgentRadius=35.0,AgentHeight=144.0,AgentStepHeight=-1.0)"));
	SaveAndSetConfig(NavMeshSection, TEXT("RuntimeGeneration"), TEXT("Dynamic"));

	World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!World)
	{
		Test.AddError(TEXT("CreateNewMap() returned null"));
		return false;
	}

	NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!NavSys)
	{
		Test.AddError(TEXT("NavigationSystem is null"));
		return false;
	}

	// Add elements to the world.
	if (!SpawnTestGeometry(Test))
	{
		return false;
	}

	if (OnPreBuild && !OnPreBuild(*this, Test))
	{
		return false;
	}

	constexpr uint8 AllBuildLocks =
		ENavigationBuildLock::NoUpdateInEditor
		| ENavigationBuildLock::NoUpdateInPIE
		| ENavigationBuildLock::InitialLock
		| ENavigationBuildLock::Custom
		| ENavigationBuildLock::AsyncLoadLock;
	NavSys->RemoveNavigationBuildLock(AllBuildLocks, UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
	
	// Deferred component registration flushes during the tick.
	TickNavigationSystem();

	NavMesh = nullptr;
	for (TObjectIterator<ARecastNavMesh> Iterator; Iterator; ++Iterator)
	{
		if (Iterator->GetWorld() == World)
		{
			NavMesh = *Iterator;
			break;
		}
	}
	if (!NavMesh)
	{
		Test.AddError(TEXT("No ARecastNavMesh found after tick"));
		return false;
	}

	SetNavMeshGenerationProperties();
	NavSys->Build();

	if (NavMesh->GetNumActiveTiles() == 0)
	{
		Test.AddError(TEXT("NavMesh has 0 tiles"));
		return false;
	}

	// Find a deterministic walkable point.
	FNavLocation ProjectedOrigin;
	const FVector ProjectQuery(0.f, 0.f, static_cast<float>(FloorHalfExtent.Z) + 50.f);
	const FVector ProjectExtent(100.f, 100.f, 500.f);
	if (!NavMesh->ProjectPoint(ProjectQuery, ProjectedOrigin, ProjectExtent))
	{
		Test.AddError(TEXT("ProjectPoint failed at center - navmesh may not cover origin"));
		return false;
	}
	NavMeshOrigin = ProjectedOrigin.Location;

	return true;
}

void FNavMeshTestEnvironment::TickNavigationSystem()
{
	GFrameCounter++;
	NavSys->Tick(0.01f);
}

void FNavMeshTestEnvironment::EnableInvokerMode()
{
	// The setter changes only the flag. A project with several supported agents spawns one navmesh per agent, and each generator
	// keeps the mode it was built with, so every navmesh of the world is restricted, not only NavMesh.
	NavSys->SetGenerateNavigationOnlyAroundNavigationInvokers(true);
	for (TActorIterator<ANavigationData> It(World); It; ++It)
	{
		// RestrictBuildingToActiveTiles is public on ANavigationData; ARecastNavMesh overrides it as protected.
		It->RestrictBuildingToActiveTiles(true);
	}
}

void FNavMeshTestEnvironment::TickPastActiveTilesUpdateInterval()
{
	World->TimeSeconds += NavSys->GetActiveTilesUpdateInterval() + 1.;
	TickNavigationSystem();
}

bool FNavMeshTestEnvironment::IsPointOnNavMesh(const FVector& Point) const
{
	if (!NavMesh)
	{
		return false;
	}
	FNavLocation OutLocation;
	const FVector Extent(50.f, 50.f, 250.f);
	return NavMesh->ProjectPoint(Point, OutLocation, Extent);
}

namespace Private
{
	struct FSharedNavMeshTestState
	{
		TUniquePtr<FNavMeshTestEnvironment> Environment;
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UNavigationSystemV1> NavSys;
		TWeakObjectPtr<ARecastNavMesh> NavMesh;
		FDelegateHandle TestStartHandle;
		FDelegateHandle AfterAllTestsHandle;
	};

	FSharedNavMeshTestState& GetSharedNavMeshTestState()
	{
		static FSharedNavMeshTestState State;
		return State;
	}

	// The config values set by the shared environment must not leak into the tests that run after the suite.
	void HandleTestStart(FAutomationTestBase* Test)
	{
		if (!Test || !Test->GetBeautifiedTestName().StartsWith(TEXT("System.Navigation.NavMesh.")))
		{
			ResetSharedNavMeshTestEnvironment();
		}
	}

	// Another test or a map load can replace the editor world between two tests, and the old world stays
	// reachable through a weak pointer until the next GC, so the editor world is compared as well.
	bool IsSharedNavMeshTestStateUsable(const FSharedNavMeshTestState& State)
	{
		const UWorld* World = State.World.Get();
		const UNavigationSystemV1* NavSys = State.NavSys.Get();
		const ARecastNavMesh* NavMesh = State.NavMesh.Get();
		return State.Environment
			&& World
			&& NavSys
			&& NavMesh
			&& GEditor
			&& GEditor->GetEditorWorldContext().World() == World
			&& FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) == NavSys
			&& NavMesh->GetWorld() == World
			&& NavMesh->GetNumActiveTiles() > 0;
	}

	// Returns the shared environment, building it when it is missing or stale, or null after reporting an error on Test.
	const FNavMeshTestEnvironment* GetSharedNavMeshTestEnvironment(FAutomationTestBase& Test)
	{
		FSharedNavMeshTestState& State = GetSharedNavMeshTestState();
		if (IsSharedNavMeshTestStateUsable(State))
		{
			return State.Environment.Get();
		}

		// Restore the config of the stale environment before the new one saves the values it overrides.
		ResetSharedNavMeshTestEnvironment();

		TUniquePtr<FNavMeshTestEnvironment> Environment = MakeUnique<FNavMeshTestEnvironment>();
		if (!Environment->Setup(Test))
		{
			return nullptr;
		}

		State.World = Environment->World;
		State.NavSys = Environment->NavSys;
		State.NavMesh = Environment->NavMesh;
		State.Environment = MoveTemp(Environment);
		FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
		State.TestStartHandle = Framework.OnTestStartEvent.AddStatic(&HandleTestStart);
		State.AfterAllTestsHandle = Framework.OnAfterAllTestsEvent.AddStatic(&ResetSharedNavMeshTestEnvironment);
		return State.Environment.Get();
	}

	FSharedNavMeshTestSnapshot TakeSharedNavMeshTestSnapshot(const FNavMeshTestEnvironment& Environment)
	{
		FSharedNavMeshTestSnapshot Snapshot;

		for (const AActor* Actor : Environment.World->PersistentLevel->Actors)
		{
			if (IsValid(Actor))
			{
				++Snapshot.ActorCount;
			}
		}

		if (const dtNavMesh* DetourMesh = Environment.NavMesh->GetRecastMesh())
		{
			const int32 MaxTiles = DetourMesh->getMaxTiles();
			Snapshot.TileSalts.Reserve(MaxTiles);
			Snapshot.TileGeometryCrcs.Reserve(MaxTiles);
			for (int32 TileIndex = 0; TileIndex < MaxTiles; ++TileIndex)
			{
				const dtMeshTile* Tile = DetourMesh->getTile(TileIndex);
				const bool bHasData = Tile && Tile->header;
				Snapshot.TileSalts.Add(bHasData ? Tile->salt : 0u);
				uint32 GeometryCrc = 0;
				if (bHasData)
				{
					const dtMeshHeader& Header = *Tile->header;
					GeometryCrc = FCrc::MemCrc32(Tile->polys, Header.polyCount * static_cast<int32>(sizeof(dtPoly)));
					GeometryCrc = FCrc::MemCrc32(Tile->verts, Header.vertCount * static_cast<int32>(sizeof(dtTileVert)), GeometryCrc);
					GeometryCrc = FCrc::MemCrc32(Tile->detailVerts, Header.detailVertCount * static_cast<int32>(sizeof(dtTileVert)), GeometryCrc);
				}
				Snapshot.TileGeometryCrcs.Add(GeometryCrc);
			}
		}

		Snapshot.DirtyAreas = Environment.NavSys->GetDefaultDirtyAreasController().DirtyAreas;
		Snapshot.bIsBuildInProgress = Environment.NavSys->IsNavigationBuildInProgress();

		Snapshot.ConfigValues = Environment.ReadSetConfigValues();

		return Snapshot;
	}
} // namespace Private

void ResetSharedNavMeshTestEnvironment()
{
	Private::FSharedNavMeshTestState& State = Private::GetSharedNavMeshTestState();
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	if (State.TestStartHandle.IsValid())
	{
		Framework.OnTestStartEvent.Remove(State.TestStartHandle);
		State.TestStartHandle.Reset();
	}
	if (State.AfterAllTestsHandle.IsValid())
	{
		Framework.OnAfterAllTestsEvent.Remove(State.AfterAllTestsHandle);
		State.AfterAllTestsHandle.Reset();
	}
	State.Environment.Reset();
	State.World.Reset();
	State.NavSys.Reset();
	State.NavMesh.Reset();
}

FSharedNavMeshTestEnvironmentScope::FSharedNavMeshTestEnvironmentScope(FAutomationTestBase& InTest)
	: Test(InTest)
	, Environment(Private::GetSharedNavMeshTestEnvironment(InTest))
{
	if (Environment)
	{
		SnapshotAtStart = Private::TakeSharedNavMeshTestSnapshot(*Environment);
	}
}

FSharedNavMeshTestEnvironmentScope::~FSharedNavMeshTestEnvironmentScope()
{
	// The environment is gone when the test reset or rebuilt it or replaced the editor world; all are changes too.
	const Private::FSharedNavMeshTestState& State = Private::GetSharedNavMeshTestState();
	if (!Environment || State.Environment.Get() != Environment || !Private::IsSharedNavMeshTestStateUsable(State))
	{
		if (Environment)
		{
			Test.AddError(TEXT("The test replaced the world, navigation system, or navmesh of the shared NavMesh test environment. A test that changes them must set up its own FNavMeshTestEnvironment."));
			ResetSharedNavMeshTestEnvironment();
		}
		return;
	}

	const Private::FSharedNavMeshTestSnapshot SnapshotAtEnd = Private::TakeSharedNavMeshTestSnapshot(*Environment);
	TArray<FString> ChangedParts;
	if (SnapshotAtEnd.ActorCount != SnapshotAtStart.ActorCount)
	{
		ChangedParts.Add(FString::Printf(TEXT("actor count %d -> %d"), SnapshotAtStart.ActorCount, SnapshotAtEnd.ActorCount));
	}
	if (SnapshotAtEnd.TileSalts != SnapshotAtStart.TileSalts || SnapshotAtEnd.TileGeometryCrcs != SnapshotAtStart.TileGeometryCrcs)
	{
		ChangedParts.Add(TEXT("navmesh tiles"));
	}
	if (SnapshotAtEnd.DirtyAreas != SnapshotAtStart.DirtyAreas)
	{
		ChangedParts.Add(FString::Printf(TEXT("queued dirty areas (%d -> %d)"), SnapshotAtStart.DirtyAreas.Num(), SnapshotAtEnd.DirtyAreas.Num()));
	}
	if (SnapshotAtEnd.bIsBuildInProgress != SnapshotAtStart.bIsBuildInProgress)
	{
		ChangedParts.Add(TEXT("navmesh build in progress"));
	}
	if (SnapshotAtEnd.ConfigValues != SnapshotAtStart.ConfigValues)
	{
		ChangedParts.Add(TEXT("navigation config"));
	}

	if (!ChangedParts.IsEmpty())
	{
		Test.AddError(FString::Printf(TEXT("The test changed the shared NavMesh test environment (%s). A test that changes it must set up its own FNavMeshTestEnvironment."),
			*FString::Join(ChangedParts, TEXT(", "))));
		ResetSharedNavMeshTestEnvironment();
	}
}

} // namespace UE::Navigation::NavMeshTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
