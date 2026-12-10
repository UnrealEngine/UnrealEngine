// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFMNavigationFilter.h"
#include "AutoRTFMNavigationTestUtils.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR && UE_AUTORTFM

#include "AI/Navigation/NavQueryFilter.h"
#include "AI/Navigation/NavigationTypes.h"
#include "AI/NavigationSystemBase.h"
#include "AutoRTFM.h"
#include "Components/BoxComponent.h"
#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Engine/CollisionProfile.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopedCVar.h"
#include "NavAreas/NavArea_Obstacle.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/NavMeshPath.h"
#include "NavMesh/PImplRecastNavMesh.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastQueryFilter.h"
#include "NavModifierComponent.h"
#include "Navigation/NavLinkProxy.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "NavigationSystemTypes.h"
#include "RHI.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::AutoRTFMNavigationTests
{
const TCHAR* const OpenFindPathVariable = TEXT("ai.nav.AllowAutoRTFMOpenFindPath");

class FRecastNavMeshTestAccess : public ARecastNavMesh
{
public:
	static dtNavMeshQuery& GetSharedQuery(ARecastNavMesh& NavMesh)
	{
		// A member pointer exposes the protected accessor without casting the actor to a test subclass.
		using FGetImplementation = FPImplRecastNavMesh* (ARecastNavMesh::*)();
		const FGetImplementation GetImplementation = &FRecastNavMeshTestAccess::GetRecastNavMeshImpl;
		return (NavMesh.*GetImplementation)()->SharedNavQuery;
	}
};

struct FNavigationFixture
{
	TStrongObjectPtr<UWorld> World;
	UNavigationSystemV1* NavigationSystem = nullptr;
	ARecastNavMesh* NavMesh = nullptr;

	FNavigationFixture()
	{
		UWorld::InitializationValues Initialization;
		Initialization.AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false)
			.ShouldSimulatePhysics(false).CreateFXSystem(false).SetTransactional(false);
		UPackage* const WorldPackage = GetTransientPackage();
		const FName WorldName = MakeUniqueObjectName(WorldPackage, UWorld::StaticClass(),
			FName("AutoRTFMNavigationWorld"));
		World.Reset(UWorld::CreateWorld(EWorldType::Editor, false, WorldName,
			WorldPackage, false, SP_NumPlatforms, &Initialization));
		REQUIRE(World.IsValid());
		GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World.Get());
		UNavigationSystemModuleConfig* const Config = NewObject<UNavigationSystemModuleConfig>();
		Config->NavigationSystemClass = UNavigationSystemV1::StaticClass();
		FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode, Config);
		NavigationSystem = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World.Get());
		REQUIRE(NavigationSystem);
		ANavMeshBoundsVolume* const Bounds = World->SpawnActor<ANavMeshBoundsVolume>();
		REQUIRE(Bounds);
		AddBox(*Bounds, FVector(3000, 750, 100), FVector(3500, 1500, 500), false);
		NavigationSystem->OnNavigationBoundsUpdated(Bounds);
		AddBoxActor(FVector(1500, 750, 0), FVector(1500, 750, 10));
		AddBoxActor(FVector(1500, 750, 300), FVector(250, 250, 300));
		AddBoxActor(FVector(3500, 750, 0), FVector(250, 250, 10));
		AddBoxActor(FVector(6000, 750, 0), FVector(250, 250, 10));
		AActor* const AreaActor = AddBoxActor(FVector(750, 750, 10), FVector(150, 250, 5));
		REQUIRE(AreaActor);
		UNavModifierComponent* const Modifier = NewObject<UNavModifierComponent>(AreaActor);
		Modifier->SetAreaClass(UNavArea_Obstacle::StaticClass());
		Modifier->RegisterComponent();
		ANavLinkProxy* const Link = World->SpawnActor<ANavLinkProxy>();
		REQUIRE(Link);
		Link->PointLinks.SetNum(1);
		FNavigationLink& PointLink = Link->PointLinks[0];
		PointLink.Left = FVector(2750, 750, 15);
		// Detour connects off-mesh endpoints within one tile or neighboring tiles.
		PointLink.Right = FVector(3500, 750, 15);
		PointLink.Direction = ENavLinkDirection::BothWays;
		FNavigationSystem::UpdateActorData(*Link);
		NavigationSystem->RemoveNavigationBuildLock(0xff,
			UNavigationSystemV1::ELockRemovalRebuildAction::NoRebuild);
		++GFrameCounter;
		NavigationSystem->Tick(0.01f);
		NavigationSystem->Build();
		NavMesh = Cast<ARecastNavMesh>(NavigationSystem->GetDefaultNavDataInstance(FNavigationSystem::DontCreate));
		REQUIRE(NavMesh);
		REQUIRE(NavMesh->GetNumActiveTiles() != 0);
	}

	~FNavigationFixture()
	{
		if (World.IsValid())
		{
			GEngine->DestroyWorldContext(World.Get());
			World->DestroyWorld(false);
		}
	}

	void AddBox(AActor& Actor, const FVector& Location, const FVector& Extent, bool bCollision)
	{
		UBoxComponent* const Box = NewObject<UBoxComponent>(&Actor);
		Box->SetMobility(EComponentMobility::Static);
		Box->SetBoxExtent(Extent);
		Box->SetWorldLocation(Location);
		Box->SetCollisionProfileName(bCollision ? UCollisionProfile::BlockAll_ProfileName :
			UCollisionProfile::NoCollision_ProfileName);
		Box->SetCanEverAffectNavigation(bCollision);
		Actor.SetRootComponent(Box);
		Box->RegisterComponent();
	}

	AActor* AddBoxActor(const FVector& Location, const FVector& Extent)
	{
		AActor* const Actor = World->SpawnActor<AActor>();
		CHECK(Actor);
		if (!Actor)
		{
			return nullptr;
		}

		AddBox(*Actor, Location, Extent, true);

		return Actor;
	}
};

struct FNavigationResult
{
	ENavigationQueryResult::Type Result = ENavigationQueryResult::Invalid;
	ENavigationQueryResult::Type CostResult = ENavigationQueryResult::Invalid;
	ENavigationQueryResult::Type LengthResult = ENavigationQueryResult::Invalid;
	TArray<FVector> Points;
	TArray<uint32> Flags;
	TArray<NavNodeRef> PointReferences;
	TArray<NavNodeRef> Corridor;
	TArray<FVector::FReal> CorridorCosts;
	FNavLocation Projection;
	double Cost = 0;
	double Length = 0;
	double QueriedCost = 0;
	double QueriedLength = 0;
	bool bPartial = false;
	bool bHasPath = false;
	bool bProjected = false;
	bool bTestPath = false;

	bool operator==(const FNavigationResult& Other) const = default;
};

FNavigationResult CaptureNavigationPath(const FPathFindingResult& Path)
{
	FNavigationResult Result;
	Result.Result = Path.Result;
	Result.bHasPath = Path.Path.IsValid();
	if (Path.Path)
	{
		Result.bPartial = Path.Path->IsPartial();
		Result.Cost = Path.Path->GetCost();
		Result.Length = Path.Path->GetLength();
		for (const FNavPathPoint& Point : Path.Path->GetPathPoints())
		{
			Result.Points.Add(Point.Location);
			Result.Flags.Add(Point.Flags);
			Result.PointReferences.Add(Point.NodeRef);
		}

		const FNavMeshPath* const NavMeshPath = Path.Path->CastPath<FNavMeshPath>();
		if (NavMeshPath)
		{
			Result.Corridor = NavMeshPath->PathCorridor;
			Result.CorridorCosts = NavMeshPath->PathCorridorCost;
		}
	}

	return Result;
}

FNavigationResult RunNavigationQuery(FNavigationFixture& Fixture, const FPathFindingQuery& Query)
{
	const FPathFindingResult Path = Fixture.NavigationSystem->FindPathSync(Query);
	FNavigationResult Result = CaptureNavigationPath(Path);
	Result.bTestPath = Fixture.NavigationSystem->TestPathSync(Query);
	Result.bProjected = Fixture.NavigationSystem->ProjectPointToNavigation(Query.StartLocation,
		Result.Projection, FVector(50, 50, 250), Fixture.NavMesh, Query.QueryFilter);
	Result.CostResult = Fixture.NavigationSystem->GetPathCost(Query.StartLocation, Query.EndLocation,
		Result.QueriedCost, Fixture.NavMesh, Query.QueryFilter);
	Result.LengthResult = Fixture.NavigationSystem->GetPathLength(Query.StartLocation, Query.EndLocation,
		Result.QueriedLength, Fixture.NavMesh, Query.QueryFilter);

	return Result;
}

TArray<uint8> CaptureNavigationState(const FNavigationFixture& Fixture, const FPathFindingQuery& Query)
{
	const dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	TArray<uint8> Bytes;
	AppendBytes(Bytes, Fixture.NavigationSystem, sizeof(UNavigationSystemV1));
	AppendBytes(Bytes, Fixture.NavMesh, sizeof(ARecastNavMesh));
	AppendBytes(Bytes, &Query, sizeof(Query));
	AppendBytes(Bytes, Mesh, sizeof(*Mesh));
	Bytes.Append(CaptureQuery(FRecastNavMeshTestAccess::GetSharedQuery(*Fixture.NavMesh)));
	for (int32 TileIndex = 0; TileIndex < Mesh->getMaxTiles(); ++TileIndex)
	{
		const dtMeshTile* const Tile = Mesh->getTile(TileIndex);
		if (Tile->header)
		{
			AppendBytes(Bytes, Tile, sizeof(*Tile));
			AppendBytes(Bytes, Tile->data, Tile->dataSize);
			AppendBytes(Bytes, Tile->links, Tile->header->maxLinkCount * sizeof(dtLink));
		}
	}

	const FNavMeshPath& Path = *Query.PathInstanceToFill->CastPath<FNavMeshPath>();
	AppendBytes(Bytes, &Path, sizeof(FNavMeshPath));
	const TArray<FNavPathPoint>& Points = Path.GetPathPoints();
	AppendBytes(Bytes, Points.GetData(), Points.Num() * sizeof(FNavPathPoint));
	AppendBytes(Bytes, Path.PathCorridor.GetData(), Path.PathCorridor.Num() * sizeof(NavNodeRef));
	AppendBytes(Bytes, Path.PathCorridorCost.GetData(),
		Path.PathCorridorCost.Num() * sizeof(FVector::FReal));
	const double Cost = Path.GetCost();
	AppendBytes(Bytes, &Cost, sizeof(Cost));

	return Bytes;
}

class FVirtualNavigationQueryFilter : public FRecastQueryFilter
{
public:
	explicit FVirtualNavigationQueryFilter(const FRecastQueryFilter& Source)
		: FRecastQueryFilter(Source)
	{
		SetIsVirtual(true);
	}

	virtual INavigationQueryFilterInterface* CreateCopy() const override
	{
		return new FVirtualNavigationQueryFilter(*this);
	}

	virtual dtReal getVirtualCost(const dtReal* Start,
		const dtReal* End,
		dtPolyRef PreviousReference,
		const dtMeshTile* PreviousTile,
		const dtPoly* PreviousPolygon,
		dtPolyRef CurrentReference,
		const dtMeshTile* CurrentTile,
		const dtPoly* CurrentPolygon,
		dtPolyRef NextReference,
		const dtMeshTile* NextTile,
		const dtPoly* NextPolygon) const override
	{
		return 2 * getInlineCost(Start, End, PreviousReference, PreviousTile, PreviousPolygon,
			CurrentReference, CurrentTile, CurrentPolygon, NextReference, NextTile, NextPolygon);
	}
};

FSharedNavQueryFilter MakeNavigationFilter(const FSharedConstNavQueryFilter& Source,
	bool bExcludeLinks = true, bool bVirtual = false)
{
	FSharedNavQueryFilter Filter = Source->GetCopy();
	FRecastQueryFilter* const Implementation = static_cast<FRecastQueryFilter*>(Filter->GetImplementation());
	CHECK(Implementation);
	if (!Implementation)
	{
		return nullptr;
	}
	Implementation->SetIsVirtual(bVirtual);
	const uint16 NavLinkFlag = ARecastNavMesh::GetNavLinkFlag();
	CHECK(NavLinkFlag != 0);
	if (NavLinkFlag == 0)
	{
		return nullptr;
	}
	if (bExcludeLinks)
	{
		Filter->SetExcludeFlags(Filter->GetExcludeFlags() | NavLinkFlag);
	}
	else
	{
		Filter->SetExcludeFlags(Filter->GetExcludeFlags() & ~NavLinkFlag);
	}

	return Filter;
}

FPathFindingQuery MakeFullQuery(FNavigationFixture& Fixture, FSharedConstNavQueryFilter Filter)
{
	FPathFindingQuery Query(Fixture.World.Get(), *Fixture.NavMesh,
		FVector(250, 750, 20), FVector(2750, 750, 20), Filter);
	Query.SetPathInstanceToUpdate(Fixture.NavMesh->CreatePathInstance<FNavMeshPath>(Query));

	return Query;
}

void CheckNavigationTransactions(FNavigationFixture& Fixture, FPathFindingQuery& Query,
	const FNavigationResult& Baseline)
{
	const auto Run = [&Fixture, &Query]()
	{
		return RunNavigationQuery(Fixture, Query);
	};
	Query.PathInstanceToFill->ResetForRepath();
	ResetQueryNodes(&FRecastNavMeshTestAccess::GetSharedQuery(*Fixture.NavMesh));
	const TArray<uint8> InitialState = CaptureNavigationState(Fixture, Query);
	AutoRTFM::Testing::Abort([&Run, &Baseline]()
	{
		CHECK(Run() == Baseline);
		AutoRTFM::AbortTransaction();
	});
	CHECK(CaptureNavigationState(Fixture, Query) == InitialState);

	AutoRTFM::Testing::Commit([&Run, &Baseline]()
	{
		CHECK(Run() == Baseline);
	});

	Query.PathInstanceToFill->ResetForRepath();
	ResetQueryNodes(&FRecastNavMeshTestAccess::GetSharedQuery(*Fixture.NavMesh));
	const TArray<uint8> Before = CaptureNavigationState(Fixture, Query);
	AutoRTFM::Testing::Abort([&Run, &Baseline]()
	{
		CHECK(Run() == Baseline);
		AutoRTFM::AbortTransaction();
	});
	CHECK_MESSAGE("Abort preserves navigation system, navmesh and path",
		CaptureNavigationState(Fixture, Query) == Before);
	AutoRTFM::Testing::Commit([&Run, &Baseline, &Fixture, &Query, &Before]()
	{
		AutoRTFM::Testing::Abort([&Run, &Baseline]()
		{
			CHECK(Run() == Baseline);
			AutoRTFM::AbortTransaction();
		});
		CHECK(CaptureNavigationState(Fixture, Query) == Before);
		CHECK(Run() == Baseline);
	});
	CHECK(RunNavigationQuery(Fixture, Query) == Baseline);
}

enum class ENavigationCase
{
	Full, Partial, Unreachable, Filter, Link
};

void TestNavigationQuery(ENavigationCase Case)
{
	FNavigationFixture Fixture;
	REQUIRE(Fixture.NavMesh);
	const FVector Start(Case == ENavigationCase::Filter ? 750 : 250, 750, 20);
	const FVector End(Case == ENavigationCase::Link ? 3500 :
		Case == ENavigationCase::Partial || Case == ENavigationCase::Unreachable ? 6000 : 2750, 750, 20);
	const FSharedConstNavQueryFilter SourceFilter = Case == ENavigationCase::Filter
		? UNavigationQueryFilter::GetQueryFilter<UAutoRTFMNavigationFilter>(*Fixture.NavMesh)
		: Fixture.NavMesh->GetDefaultQueryFilter();
	// Excluding nav links makes the filter eligible for Open. The Link case keeps them, so its Open run takes the normal solve.
	FSharedNavQueryFilter Filter = MakeNavigationFilter(SourceFilter, Case != ENavigationCase::Link);
	REQUIRE(Filter);
	FPathFindingQuery Query(Fixture.World.Get(), *Fixture.NavMesh, Start, End, Filter);
	Query.SetAllowPartialPaths(Case != ENavigationCase::Unreachable);
	Query.SetPathInstanceToUpdate(Fixture.NavMesh->CreatePathInstance<FNavMeshPath>(Query));
	const FNavigationResult Baseline = RunNavigationQuery(Fixture, Query);
	REQUIRE(Baseline.bProjected);
	if (Case == ENavigationCase::Filter)
	{
		FSharedNavQueryFilter UnweightedFilter = MakeNavigationFilter(Fixture.NavMesh->GetDefaultQueryFilter());
		REQUIRE(UnweightedFilter);
		const FNavigationResult Unweighted = RunNavigationQuery(Fixture,
			FPathFindingQuery(Fixture.World.Get(), *Fixture.NavMesh, Start, End, UnweightedFilter));
		REQUIRE(Unweighted.Result == ENavigationQueryResult::Success);
		CHECK(Baseline.Cost < Unweighted.Cost);
	}
	if (Case == ENavigationCase::Unreachable)
	{
		CHECK(Baseline.Result == ENavigationQueryResult::Fail);
		CHECK(!Baseline.bTestPath);
	}
	else
	{
		REQUIRE(Baseline.Result == ENavigationQueryResult::Success);
		CHECK(Baseline.bPartial == (Case == ENavigationCase::Partial));
		CHECK(!Baseline.Points.IsEmpty());
		CHECK(Baseline.Cost > 0);
		CHECK(Baseline.Length > 0);
		if (Case != ENavigationCase::Partial)
		{
			CHECK(Baseline.bTestPath);
			CHECK(Baseline.CostResult == ENavigationQueryResult::Success);
			CHECK(Baseline.LengthResult == ENavigationQueryResult::Success);
			CHECK(Baseline.QueriedCost > 0);
			CHECK(Baseline.QueriedLength > 0);
		}
		if (Case == ENavigationCase::Link)
		{
			bool bHasLinkPoint = false;
			for (uint32 Flags : Baseline.Flags)
			{
				bHasLinkPoint |= FNavMeshNodeFlags(Flags).IsNavLink();
			}

			CHECK(bHasLinkPoint);
		}
	}

	// Outside a transaction FindPath never uses Open, so both runs must match the same baseline.
	for (const bool bAllowOpen : { false, true })
	{
		const FScopedCVar<bool> OpenFindPath(OpenFindPathVariable, bAllowOpen);
		CheckNavigationTransactions(Fixture, Query, Baseline);
	}
}

void TestOpenNavMeshDestruction(bool bCommit)
{
	const FScopedCVar<bool> OpenFindPath(OpenFindPathVariable, true);
	FNavigationFixture Fixture;
	REQUIRE(Fixture.NavMesh);
	REQUIRE(Fixture.NavMesh->GetNumActiveTiles() != 0);
	FSharedNavQueryFilter Filter = MakeNavigationFilter(Fixture.NavMesh->GetDefaultQueryFilter());
	REQUIRE(Filter);
	FPathFindingQuery Query = MakeFullQuery(Fixture, Filter);
	const FNavigationResult Baseline = RunNavigationQuery(Fixture, Query);
	REQUIRE(Baseline.Result == ENavigationQueryResult::Success);
	AutoRTFM::Testing::Commit([&Fixture, &Query, &Baseline]()
	{
		CHECK(RunNavigationQuery(Fixture, Query) == Baseline);
	});
	ResetQueryNodes(&FRecastNavMeshTestAccess::GetSharedQuery(*Fixture.NavMesh));
	const TArray<uint8> Before = CaptureNavigationState(Fixture, Query);
	const AutoRTFM::ETransactionResult Transaction = AutoRTFM::Transact(
		[&Fixture, bCommit]()
		{
			Fixture.NavMesh->CleanUp();
			CHECK(Fixture.NavMesh->GetRecastMesh() == nullptr);
			if (!bCommit)
			{
				AutoRTFM::AbortTransaction();
			}
		});
	if (bCommit)
	{
		CHECK(Transaction == AutoRTFM::ETransactionResult::Committed);
		CHECK(Fixture.NavMesh->GetRecastMesh() == nullptr);
		// CleanUp clears the registration flag, so remove the remaining system registration before teardown.
		Fixture.NavigationSystem->UnregisterNavData(Fixture.NavMesh);
	}
	else
	{
		CHECK(Transaction == AutoRTFM::ETransactionResult::AbortedByRequest);
		REQUIRE(Fixture.NavMesh->GetRecastMesh());
		CHECK(CaptureNavigationState(Fixture, Query) == Before);
		AutoRTFM::Testing::Commit([&Fixture, &Query, &Baseline]()
		{
			CHECK(RunNavigationQuery(Fixture, Query) == Baseline);
		});
	}
}

void TestOpenFilterFallback()
{
	const FScopedCVar<bool> OpenFindPath(OpenFindPathVariable, true);
	FNavigationFixture Fixture;
	REQUIRE(Fixture.NavMesh);
	REQUIRE(Fixture.NavMesh->GetNumActiveTiles() != 0);
	FSharedNavQueryFilter Filter = MakeNavigationFilter(
		UNavigationQueryFilter::GetQueryFilter(*Fixture.NavMesh, Fixture.World.Get(),
			UAutoRTFMNavigationFilter::StaticClass()), true, true);
	REQUIRE(Filter);
	const FRecastQueryFilter* const Implementation = static_cast<const FRecastQueryFilter*>(
		Filter->GetImplementation());
	REQUIRE(Implementation->getIsVirtual());
	const FVirtualNavigationQueryFilter VirtualImplementation(*Implementation);
	Filter->SetFilterImplementation(&VirtualImplementation);
	FSharedNavQueryFilter InlineFilter = MakeNavigationFilter(Filter, true, false);
	REQUIRE(InlineFilter);
	FPathFindingQuery InlineQuery = MakeFullQuery(Fixture, InlineFilter);
	const FNavigationResult InlineBaseline = RunNavigationQuery(Fixture, InlineQuery);
	REQUIRE(InlineBaseline.Result == ENavigationQueryResult::Success);
	REQUIRE(!InlineBaseline.bPartial);
	FPathFindingQuery Query = MakeFullQuery(Fixture, Filter);
	const FNavigationResult Baseline = RunNavigationQuery(Fixture, Query);
	REQUIRE(Baseline.Result == ENavigationQueryResult::Success);
	REQUIRE(!Baseline.bPartial);
	REQUIRE(!Baseline.Points.IsEmpty());
	REQUIRE(Baseline.Points.Last().Equals(Query.EndLocation, 30));
	REQUIRE(Baseline.Cost > InlineBaseline.Cost);
	CheckNavigationTransactions(Fixture, Query, Baseline);
}

void TestOpenLinkTripwire()
{
	const FScopedCVar<bool> OpenFindPath(OpenFindPathVariable, true);
	FNavigationFixture Fixture;
	REQUIRE(Fixture.NavMesh);
	REQUIRE(Fixture.NavMesh->GetNumActiveTiles() != 0);
	FSharedNavQueryFilter Filter = MakeNavigationFilter(Fixture.NavMesh->GetDefaultQueryFilter(), false);
	REQUIRE(Filter);
	FPathFindingQuery Query(Fixture.World.Get(), *Fixture.NavMesh,
		FVector(250, 750, 20), FVector(3500, 750, 20), Filter);
	Query.SetPathInstanceToUpdate(Fixture.NavMesh->CreatePathInstance<FNavMeshPath>(Query));
	const FNavigationResult TraversableBaseline = RunNavigationQuery(Fixture, Query);
	REQUIRE(TraversableBaseline.Result == ENavigationQueryResult::Success);
	REQUIRE(!TraversableBaseline.bPartial);
	REQUIRE(!TraversableBaseline.Points.IsEmpty());
	REQUIRE(TraversableBaseline.Points.Last().Equals(Query.EndLocation, 30));
	bool bTraversedLink = false;
	for (uint32 Flags : TraversableBaseline.Flags)
	{
		bTraversedLink |= FNavMeshNodeFlags(Flags).IsNavLink();
	}
	REQUIRE(bTraversedLink);
	dtNavMesh* const Mesh = Fixture.NavMesh->GetRecastMesh();
	const dtNavMesh* const ReadMesh = Mesh;
	constexpr uint64 LinkId = 0xffffffffffffffffull;
	REQUIRE(Fixture.NavigationSystem->GetCustomLink(FNavLinkId(LinkId)) == nullptr);
	bool bChangedLink = false;
	for (int32 TileIndex = 0; TileIndex < Mesh->getMaxTiles(); ++TileIndex)
	{
		const dtMeshTile* const Tile = ReadMesh->getTile(TileIndex);
		if (Tile->header && Tile->header->offMeshConCount > 0)
		{
			const dtPolyRef Reference = Mesh->getPolyRefBase(Tile) | Tile->header->offMeshBase;
			uint16 Flags = 0;
			REQUIRE(dtStatusSucceed(Mesh->getPolyFlags(Reference, &Flags)));
			REQUIRE((Flags & ARecastNavMesh::GetNavLinkFlag()) != 0);
			REQUIRE(Tile->offMeshCons[0].userId == 0);
			// A malformed link bypasses the flag exclusion but must still run the real link filter.
			REQUIRE(dtStatusSucceed(Mesh->setPolyFlags(Reference,
				Flags & ~ARecastNavMesh::GetNavLinkFlag())));
			Tile->offMeshCons[0].userId = LinkId;
			bChangedLink = true;
			break;
		}
	}

	REQUIRE(bChangedLink);
	Filter->SetExcludeFlags(Filter->GetExcludeFlags() | ARecastNavMesh::GetNavLinkFlag());
	Query.PathInstanceToFill->ResetForRepath();
	const FNavigationResult Baseline = RunNavigationQuery(Fixture, Query);
	REQUIRE(Baseline.Result == ENavigationQueryResult::Success);
	REQUIRE(Baseline.bPartial);
	for (uint32 Flags : Baseline.Flags)
	{
		CHECK(!FNavMeshNodeFlags(Flags).IsNavLink());
	}

	CheckNavigationTransactions(Fixture, Query, Baseline);
}
}

#define AUTORTFM_NAVIGATION_QUERY_TEST(Name) \
	TEST_CASE_NAMED(FAutoRTFMNavigationSystem##Name, "AutoRTFM.Navigation.System." #Name, \
		"[EngineFilter][ProgramContext][CommandletContext]") \
	{ \
		UE::AutoRTFMNavigationTests::TestNavigationQuery(UE::AutoRTFMNavigationTests::ENavigationCase::Name); \
	}

AUTORTFM_NAVIGATION_QUERY_TEST(Full)
AUTORTFM_NAVIGATION_QUERY_TEST(Partial)
AUTORTFM_NAVIGATION_QUERY_TEST(Unreachable)
AUTORTFM_NAVIGATION_QUERY_TEST(Filter)
AUTORTFM_NAVIGATION_QUERY_TEST(Link)

#undef AUTORTFM_NAVIGATION_QUERY_TEST

TEST_CASE_NAMED(FAutoRTFMNavigationOpenDestroyCommit, "AutoRTFM.Navigation.System.OpenDestroyCommit",
	"[EngineFilter][ProgramContext][CommandletContext]")
{
	UE::AutoRTFMNavigationTests::TestOpenNavMeshDestruction(true);
}

TEST_CASE_NAMED(FAutoRTFMNavigationOpenDestroyAbort, "AutoRTFM.Navigation.System.OpenDestroyAbort",
	"[EngineFilter][ProgramContext][CommandletContext]")
{
	UE::AutoRTFMNavigationTests::TestOpenNavMeshDestruction(false);
}

TEST_CASE_NAMED(FAutoRTFMNavigationOpenFilterFallback, "AutoRTFM.Navigation.System.OpenFilterFallback",
	"[EngineFilter][ProgramContext][CommandletContext]")
{
	UE::AutoRTFMNavigationTests::TestOpenFilterFallback();
}

TEST_CASE_NAMED(FAutoRTFMNavigationOpenLinkTripwire, "AutoRTFM.Navigation.System.OpenLinkTripwire",
	"[EngineFilter][ProgramContext][CommandletContext]")
{
	UE::AutoRTFMNavigationTests::TestOpenLinkTripwire();
}

#endif

