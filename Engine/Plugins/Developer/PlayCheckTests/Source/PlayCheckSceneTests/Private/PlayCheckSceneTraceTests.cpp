// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneTraceTests.h"
#include "Camera/CameraActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/Paths.h"
#include "ModularTestSuite.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "PlayCheckSceneTrace.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshCompiler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckSceneTraceTests)

namespace UE::PlayCheckSceneTests::Trace
{
	FPlayCheckSceneTraceQuery LineQuery(const TCHAR* From, const TCHAR* To)
	{
		FPlayCheckSceneTraceQuery Query;
		Query.From = From;
		Query.To = To;
		return Query;
	}

	template <typename EntryType>
	const EntryType* FindNamed(const TArray<EntryType>& Entries, const TCHAR* Name)
	{
		return Entries.FindByPredicate([Name](const EntryType& Entry) { return Entry.Name == Name; });
	}

	template <typename ResultType>
	ResultType Expect(UModularTest& Test, TValueOrError<ResultType, FString>&& Result)
	{
		if (Result.HasError())
		{
			Test.AddError(FString::Printf(TEXT("query failed: %s"), *Result.GetError()));
			return ResultType();
		}
		return Result.StealValue();
	}

	template <typename ResultType>
	FString ErrorOf(TValueOrError<ResultType, FString>&& Result)
	{
		return Result.HasError() ? Result.GetError() : FString();
	}

	/** The corners of the box from Min to Max, for a convex collision element. */
	TArray<FVector> BoxCorners(const FVector& Min, const FVector& Max)
	{
		TArray<FVector> Corners;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			Corners.Add(FVector((Corner & 1) ? Max.X : Min.X, (Corner & 2) ? Max.Y : Min.Y, (Corner & 4) ? Max.Z : Min.Z));
		}
		return Corners;
	}

	/** The paths the scene console commands log as they write their files, as they log them. */
	class FTraceFileCapture : public FOutputDevice
	{
	public:
		virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			static const FString Tag = TEXT("[PlayCheckScene] trace_file=");
			const FString Line(Text);
			const int32 At = Line.Find(Tag);
			if (At != INDEX_NONE)
			{
				FScopeLock Lock(&Mutex);
				Paths.Add(Line.RightChop(At + Tag.Len()).TrimEnd());
			}
		}
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		FCriticalSection Mutex;
		TArray<FString> Paths;
	};
}

AActor* UPlayCheckSceneTraceTestBase::SpawnBox(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FVector& Scale, const FRotator& Rotation)
{
	AActor* const Actor = Spawn(Suite, Name, Location);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	GiveCube(Actor);
	Actor->SetActorScale3D(Scale);
	Actor->SetActorRotation(Rotation);
	return Actor;
}

AActor* UPlayCheckSceneTraceTestBase::SpawnSphere(UModularTestSuite* Suite, const TCHAR* Name, const FVector& Location, const FRotator& Rotation)
{
	AStaticMeshActor* const Actor = Cast<AStaticMeshActor>(Spawn(Suite, Name, Location));
	UStaticMesh* const SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (Actor == nullptr || SphereMesh == nullptr)
	{
		AddError(TEXT("could not spawn the engine sphere"));
		return nullptr;
	}
#if WITH_EDITOR
	FStaticMeshCompilingManager::Get().FinishCompilation({ SphereMesh });
#endif
	Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
	Actor->GetStaticMeshComponent()->SetStaticMesh(SphereMesh);
	Actor->SetActorRotation(Rotation);
	return Actor;
}

void UPlayCheckSceneTraceTestBase::FlushPhysics(UModularTestSuite* Suite)
{
	if (FPhysScene* const Scene = Suite->GetTestWorld()->GetPhysicsScene())
	{
		Scene->Flush();
	}
	else
	{
		AddError(TEXT("the test world has no physics scene"));
	}
}

void UPlayCheckSceneTraceTest_HitsNearestBlockerFirst::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Near"), FVector(300.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Far"), FVector(600.0, 0.0, 0.0));
	// Along +Y: a box whose component blocks Visibility but whose one shape ignores it, then a box that blocks.
	AActor* const Shell = SpawnBox(Suite, TEXT("Shell"), FVector(0.0, 300.0, 0.0));
	SpawnBox(Suite, TEXT("Core"), FVector(0.0, 600.0, 0.0));
	UPrimitiveComponent* const ShellBody = Shell != nullptr ? Cast<UPrimitiveComponent>(Shell->GetRootComponent()) : nullptr;
	if (ShellBody != nullptr && ShellBody->GetBodyInstance() != nullptr)
	{
		FCollisionResponseContainer ShapeResponses = ShellBody->GetCollisionResponseToChannels();
		ShapeResponses.SetResponse(ECC_Visibility, ECR_Ignore);
		ShellBody->GetBodyInstance()->SetShapeResponseToChannels(0, ShapeResponses);
	}
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	const FPlayCheckSceneTrace First = Expect(*this, UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("point:0,0,0"), TEXT("point:1000,0,0"))));
	TEST_ASSERT_TRUE(TEXT("blocked"), First.bBlocked);
	TEST_ASSERT_EQUAL_INT(TEXT("length"), First.Length, 1000);
	TEST_ASSERT_FALSE(TEXT("no target actor, so no bReachedTarget"), First.bReachedTarget.IsSet());
	TEST_ASSERT_EQUAL_INT(TEXT("stops at the first blocker"), First.Hits.Num(), 1);
	if (First.Hits.Num() == 1)
	{
		const FPlayCheckSceneHit& Hit = First.Hits[0];
		TEST_ASSERT_EQUAL_STRING(TEXT("the near box"), Hit.Name, TEXT("Near"));
		TEST_ASSERT_EQUAL_INT(TEXT("its near face is 250 cm away"), Hit.Distance, 250);
		TEST_ASSERT_EQUAL_FLOAT(TEXT("the face points back at the start"), Hit.Normal.X, -1.0f);
		TEST_ASSERT_EQUAL_INT(TEXT("a vertical face is a 90 degree slope"), Hit.SlopeDegrees, 90);
		TEST_ASSERT_TRUE(TEXT("it blocks Visibility"), Hit.bBlocking);
		TEST_ASSERT_EQUAL_INT(TEXT("hit point x"), FMath::RoundToInt32(Hit.Location.X), 250);
		TEST_ASSERT_TRUE(TEXT("the actor reference is set"), Hit.Actor != nullptr);
	}

	FPlayCheckSceneTraceQuery All = LineQuery(TEXT("point:0,0,0"), TEXT("point:1000,0,0"));
	All.bAllHits = true;
	const FPlayCheckSceneTrace Through = Expect(*this, UE::PlayCheckScene::TraceScene(World, All));
	TEST_ASSERT_EQUAL_INT(TEXT("AllHits goes through both boxes"), Through.Hits.Num(), 2);
	if (Through.Hits.Num() == 2)
	{
		TEST_ASSERT_EQUAL_STRING(TEXT("nearest first"), Through.Hits[0].Name, TEXT("Near"));
		TEST_ASSERT_EQUAL_STRING(TEXT("then the far box"), Through.Hits[1].Name, TEXT("Far"));
		TEST_ASSERT_EQUAL_INT(TEXT("the far face distance"), Through.Hits[1].Distance, 550);
		TEST_ASSERT_TRUE(TEXT("both block the channel"), Through.Hits[0].bBlocking && Through.Hits[1].bBlocking);
	}

	FPlayCheckSceneTraceQuery Capped = All;
	Capped.MaxHits = 1;
	const FPlayCheckSceneTrace Truncated = Expect(*this, UE::PlayCheckScene::TraceScene(World, Capped));
	TEST_ASSERT_EQUAL_INT(TEXT("MaxHits caps the list"), Truncated.Hits.Num(), 1);
	TEST_ASSERT_TRUE(TEXT("and says so"), Truncated.bTruncated);

	TEST_ASSERT_TRUE(TEXT("the shell's component blocks Visibility, its shape does not"), ShellBody != nullptr && ShellBody->GetBodyInstance() != nullptr
		&& ShellBody->GetCollisionResponseToChannel(ECC_Visibility) == ECR_Block
		&& ShellBody->GetBodyInstance()->GetShapeResponseToChannels(0).GetResponse(ECC_Visibility) == ECR_Ignore);
	FPlayCheckSceneTraceQuery ToCore = LineQuery(TEXT("point:0,0,0"), TEXT("Core"));
	ToCore.bAllHits = true;
	const FPlayCheckSceneTrace PastShell = Expect(*this, UE::PlayCheckScene::TraceScene(World, ToCore));
	TEST_ASSERT_EQUAL_INT(TEXT("AllHits lists the shell and the core"), PastShell.Hits.Num(), 2);
	if (PastShell.Hits.Num() == 2)
	{
		TEST_ASSERT_EQUAL_STRING(TEXT("the shell first"), PastShell.Hits[0].Name, TEXT("Shell"));
		TEST_ASSERT_FALSE(TEXT("the shell's shape lets Visibility through"), PastShell.Hits[0].bBlocking);
		TEST_ASSERT_TRUE(TEXT("the core blocks"), PastShell.Hits[1].bBlocking);
	}
	TEST_ASSERT_TRUE(TEXT("blocked by the core"), PastShell.bBlocked);
	TEST_ASSERT_TRUE(TEXT("so the trace reaches its target"), PastShell.bReachedTarget.Get(false));
	ToCore.bAllHits = false;
	const FPlayCheckSceneTrace ChannelOnly = Expect(*this, UE::PlayCheckScene::TraceScene(World, ToCore));
	TEST_ASSERT_TRUE(TEXT("without AllHits too: the core is the one hit, and blocks"), ChannelOnly.Hits.Num() == 1 && ChannelOnly.Hits[0].Name == TEXT("Core")
		&& ChannelOnly.Hits[0].bBlocking && ChannelOnly.bReachedTarget.Get(false));
}

void UPlayCheckSceneTraceTest_SaysWhatIsInTheWay::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Wall"), FVector(300.0, 0.0, 0.0), FVector(0.2, 3.0, 3.0));
	SpawnBox(Suite, TEXT("Hidden"), FVector(600.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Open"), FVector(0.0, 600.0, 0.0));
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	const FPlayCheckSceneTrace ToHidden = Expect(*this, UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("point:0,0,0"), TEXT("Hidden"))));
	TEST_ASSERT_TRUE(TEXT("To an actor sets bReachedTarget"), ToHidden.bReachedTarget.IsSet());
	TEST_ASSERT_FALSE(TEXT("the wall is in the way"), ToHidden.bReachedTarget.Get(true));
	TEST_ASSERT_TRUE(TEXT("first hit is the wall"), ToHidden.Hits.Num() > 0 && ToHidden.Hits[0].Name == TEXT("Wall"));
	TEST_ASSERT_EQUAL_STRING(TEXT("To names the target"), ToHidden.To.Name, TEXT("Hidden"));
	TEST_ASSERT_EQUAL_INT(TEXT("and ends at its bounds centre"), FMath::RoundToInt32(ToHidden.To.Location.X), 600);

	const FPlayCheckSceneTrace ToOpen = Expect(*this, UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("point:0,0,0"), TEXT("Open"))));
	TEST_ASSERT_TRUE(TEXT("nothing else is in the way of the open box"), ToOpen.bReachedTarget.Get(false));
	TEST_ASSERT_TRUE(TEXT("the hit is the target itself"), ToOpen.Hits.Num() > 0 && ToOpen.Hits[0].Name == TEXT("Open"));

	const FPlayCheckSceneTrace FromActor = Expect(*this, UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("Hidden"), TEXT("point:1000,0,0"))));
	TEST_ASSERT_EQUAL_STRING(TEXT("From an actor starts at it"), FromActor.From.Name, TEXT("Hidden"));
	TEST_ASSERT_FALSE(TEXT("and never hits itself"), FromActor.bBlocked);
}

void UPlayCheckSceneTraceTest_TracesAlongFacingAndSweeps::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Ahead"), FVector(400.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Side"), FVector(0.0, 400.0, 0.0));
	SpawnBox(Suite, TEXT("NearMiss"), FVector(-500.0, 120.0, 0.0));
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	FPlayCheckSceneTraceQuery Facing = LineQuery(TEXT("point:0,0,0,90"), TEXT(""));
	Facing.Distance = 1000.0;
	const FPlayCheckSceneTrace Turned = Expect(*this, UE::PlayCheckScene::TraceScene(World, Facing));
	TEST_ASSERT_EQUAL_FLOAT(TEXT("yaw 90 traces along +Y"), Turned.Direction.Y, 1.0f);
	TEST_ASSERT_TRUE(TEXT("and hits the side box"), Turned.Hits.Num() == 1 && Turned.Hits[0].Name == TEXT("Side"));
	TEST_ASSERT_EQUAL_INT(TEXT("its face distance"), Turned.Hits.Num() == 1 ? Turned.Hits[0].Distance : -1, 350);
	TEST_ASSERT_EQUAL_INT(TEXT("the end is Distance along the facing"), FMath::RoundToInt32(Turned.To.Location.Y), 1000);

	FPlayCheckSceneTraceQuery Along = Facing;
	Along.Direction = FVector(2.0, 0.0, 0.0);
	const FPlayCheckSceneTrace Forward = Expect(*this, UE::PlayCheckScene::TraceScene(World, Along));
	TEST_ASSERT_TRUE(TEXT("an explicit Direction wins over the facing"), Forward.Hits.Num() == 1 && Forward.Hits[0].Name == TEXT("Ahead"));

	FPlayCheckSceneTraceQuery Line = Facing;
	Line.Direction = FVector(-1.0, 0.0, 0.0);
	const FPlayCheckSceneTrace Missed = Expect(*this, UE::PlayCheckScene::TraceScene(World, Line));
	TEST_ASSERT_EQUAL_INT(TEXT("a line passes 70 cm beside the box"), Missed.Hits.Num(), 0);
	TEST_ASSERT_FALSE(TEXT("so nothing blocks"), Missed.bBlocked);

	FPlayCheckSceneTraceQuery Sweep = Line;
	Sweep.Radius = 100.0;
	const FPlayCheckSceneTrace Swept = Expect(*this, UE::PlayCheckScene::TraceScene(World, Sweep));
	TEST_ASSERT_TRUE(TEXT("a 100 cm sphere touches it"), Swept.Hits.Num() == 1 && Swept.Hits[0].Name == TEXT("NearMiss"));
	if (Swept.Hits.Num() == 1)
	{
		// The sphere's centre stops where it first touches the box's corner edge: sqrt(100^2 - 70^2) short of x = -450.
		TEST_ASSERT_GT_INT(TEXT("sweep distance, low"), Swept.Hits[0].Distance, 376);
		TEST_ASSERT_LT_INT(TEXT("sweep distance, high"), Swept.Hits[0].Distance, 382);
	}
}

void UPlayCheckSceneTraceTest_MeasuresCover::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Target_Open"), FVector(0.0, 600.0, 0.0));
	// A low wall up to z = 10: from the origin only the ray to the target's top passes over it.
	SpawnBox(Suite, TEXT("LowWall"), FVector(300.0, 0.0, -40.0), FVector(0.2, 3.0, 1.0));
	SpawnBox(Suite, TEXT("Target_Partial"), FVector(600.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("TallWall"), FVector(-300.0, 0.0, 0.0), FVector(0.2, 3.0, 3.0));
	SpawnBox(Suite, TEXT("Target_Covered"), FVector(-600.0, 0.0, 0.0));
	FlushPhysics(Suite);

	FPlayCheckSceneSightQuery Query;
	Query.From = TEXT("point:0,0,0");
	Query.NamePattern = TEXT("Target_");
	const FPlayCheckSceneSight Sight = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(*Suite->GetTestWorld(), Query));
	TEST_ASSERT_EQUAL_INT(TEXT("three targets"), Sight.Targets.Num(), 3);
	TEST_ASSERT_EQUAL_INT(TEXT("matched"), Sight.Stats.Matched, 3);
	TEST_ASSERT_EQUAL_INT(TEXT("five rays each"), Sight.Stats.Queries, 15);

	const FPlayCheckSceneSightTarget* const Open = FindNamed(Sight.Targets, TEXT("Target_Open"));
	TEST_ASSERT_TRUE(TEXT("open target listed"), Open != nullptr);
	if (Open != nullptr)
	{
		TEST_ASSERT_TRUE(TEXT("open: visible"), Open->Sight.bVisible && Open->Sight.bCenterVisible);
		TEST_ASSERT_EQUAL_FLOAT(TEXT("open: all rays reach it"), Open->Sight.VisibleFraction, 1.0f);
		TEST_ASSERT_EQUAL_INT(TEXT("open: rays"), Open->Sight.RaysTested, 5);
		TEST_ASSERT_FALSE(TEXT("open: no blocker"), Open->Sight.BlockedByName.IsSet());
		TEST_ASSERT_EQUAL_INT(TEXT("open: bearing from the origin's facing"), Open->Bearing, 90);
	}
	const FPlayCheckSceneSightTarget* const Partial = FindNamed(Sight.Targets, TEXT("Target_Partial"));
	TEST_ASSERT_TRUE(TEXT("partial target listed"), Partial != nullptr);
	if (Partial != nullptr)
	{
		TEST_ASSERT_TRUE(TEXT("partial: visible over the wall"), Partial->Sight.bVisible);
		TEST_ASSERT_FALSE(TEXT("partial: but not its centre"), Partial->Sight.bCenterVisible);
		TEST_ASSERT_EQUAL_INT(TEXT("partial: only the top ray"), Partial->Sight.RaysVisible, 1);
		TEST_ASSERT_EQUAL_FLOAT(TEXT("partial: fraction"), Partial->Sight.VisibleFraction, 0.2f);
		TEST_ASSERT_EQUAL_STRING(TEXT("partial: blocked by the low wall"), Partial->Sight.BlockedByName.Get(TEXT("")), TEXT("LowWall"));
		TEST_ASSERT_EQUAL_INT(TEXT("partial: at its face"), Partial->Sight.BlockedAtDistance.Get(-1), 290);
	}
	const FPlayCheckSceneSightTarget* const Covered = FindNamed(Sight.Targets, TEXT("Target_Covered"));
	TEST_ASSERT_TRUE(TEXT("covered target listed"), Covered != nullptr);
	if (Covered != nullptr)
	{
		TEST_ASSERT_FALSE(TEXT("covered: not visible"), Covered->Sight.bVisible);
		TEST_ASSERT_EQUAL_FLOAT(TEXT("covered: no ray reaches it"), Covered->Sight.VisibleFraction, 0.0f);
		TEST_ASSERT_EQUAL_STRING(TEXT("covered: blocked by the tall wall"), Covered->Sight.BlockedByName.Get(TEXT("")), TEXT("TallWall"));
		TEST_ASSERT_TRUE(TEXT("covered: the blocker reference is set"), Covered->Sight.BlockedBy != nullptr);
	}

	// A plank 20 cm thick along X and 200 cm long along Y, seen at 45 degrees from 300 cm off on both axes. A side point
	// placed by the plank's width along the view's side axis lands 44 cm off it in X, at (3256, 3344), where a post stands;
	// each side point must stay on the plank (within 10 cm in X), so no ray ends in the post.
	SpawnBox(Suite, TEXT("Plank"), FVector(3300.0, 3300.0, 0.0), FVector(0.2, 2.0, 1.0));
	SpawnBox(Suite, TEXT("Post"), FVector(3256.0, 3344.0, 0.0), FVector(0.2, 0.2, 1.0));
	FlushPhysics(Suite);
	FPlayCheckSceneSightQuery PlankQuery;
	PlankQuery.From = TEXT("point:3000,3000,0");
	PlankQuery.NamePattern = TEXT("Plank");
	const FPlayCheckSceneSight PlankSight = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(*Suite->GetTestWorld(), PlankQuery));
	TEST_ASSERT_TRUE(TEXT("a narrow target at an angle: all five rays land on it"), PlankSight.Targets.Num() == 1
		&& PlankSight.Targets[0].Sight.RaysVisible == 5 && PlankSight.Targets[0].Sight.RaysTested == 5);

	// A 200 cm target with a wall inside it, 50 cm behind its front face: the target's own face is what each ray meets,
	// so it is in plain sight, even when other targets are ignored.
	SpawnBox(Suite, TEXT("Hollow_Target"), FVector(0.0, -2600.0, 0.0), FVector(2.0, 2.0, 2.0));
	SpawnBox(Suite, TEXT("Inner_Wall"), FVector(0.0, -2560.0, 0.0), FVector(6.0, 0.2, 6.0));
	FlushPhysics(Suite);
	FPlayCheckSceneSightQuery Hollow;
	Hollow.From = TEXT("point:0,-2000,0");
	Hollow.NamePattern = TEXT("Hollow_Target");
	Hollow.bIgnoreOtherTargets = true;
	const FPlayCheckSceneSight HollowSight = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(*Suite->GetTestWorld(), Hollow));
	TEST_ASSERT_TRUE(TEXT("ignoring other targets, a target still stops its own rays"), HollowSight.Targets.Num() == 1
		&& HollowSight.Targets[0].Sight.RaysVisible == 5 && !HollowSight.Targets[0].Sight.BlockedByName.IsSet());
	FPlayCheckSceneOverlapQuery HollowOverlap;
	HollowOverlap.Center = TEXT("point:0,-2000,0");
	HollowOverlap.Radius = 700.0;
	HollowOverlap.NamePattern = TEXT("Hollow_Target");
	HollowOverlap.bCheckLineOfSight = true;
	HollowOverlap.bIgnoreOtherTargets = true;
	const FPlayCheckSceneOverlap HollowListed = Expect(*this, UE::PlayCheckScene::OverlapScene(*Suite->GetTestWorld(), HollowOverlap));
	TEST_ASSERT_TRUE(TEXT("and so in an overlap's sight check"), HollowListed.Actors.Num() == 1 && HollowListed.Actors[0].Sight.IsSet()
		&& HollowListed.Actors[0].Sight->RaysVisible == 5);

	Query.Radius = 100.0;
	const FPlayCheckSceneSight Near = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(*Suite->GetTestWorld(), Query));
	TEST_ASSERT_EQUAL_INT(TEXT("Radius leaves out targets farther away"), Near.Targets.Num(), 0);
}

void UPlayCheckSceneTraceTest_ProbesGround::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	// A 2000 x 2000 cm floor whose top is z = 0.
	AActor* const Floor = SpawnBox(Suite, TEXT("Floor"), FVector(0.0, 0.0, -50.0), FVector(20.0, 20.0, 1.0));
	SpawnBox(Suite, TEXT("Crate_Resting"), FVector(0.0, 0.0, 50.0));
	SpawnBox(Suite, TEXT("Crate_Floating"), FVector(300.0, 0.0, 250.0));
	SpawnBox(Suite, TEXT("Crate_OffEdge"), FVector(5000.0, 0.0, 50.0));
	AActor* const Ramp30 = SpawnBox(Suite, TEXT("Ramp30"), FVector(0.0, 3000.0, -50.0), FVector(5.0, 5.0, 1.0), FRotator(0.0, 0.0, 30.0));
	SpawnBox(Suite, TEXT("Ramp60"), FVector(0.0, 5000.0, -50.0), FVector(5.0, 5.0, 1.0), FRotator(0.0, 0.0, 60.0));
	// Rolled balls: a turned sphere's render bounds are a turned box, reaching up to 36 cm below the ball, so these
	// read as sunk in unless the ball's own collision is measured.
	const FRotator Rolled(35.0, 45.0, 30.0);
	SpawnSphere(Suite, TEXT("Ball_Resting"), FVector(600.0, 0.0, 50.0), Rolled);
	SpawnSphere(Suite, TEXT("Ball_Up"), FVector(600.0, 300.0, 150.0), Rolled);
	SpawnSphere(Suite, TEXT("Ball_Sunk"), FVector(600.0, 600.0, 30.0), Rolled);
	// A ball sunk 20 cm straight down into the 30 degree ramp, 150 cm along it from the point probed below: 17.3 cm
	// along the ramp's normal.
	if (Ramp30 != nullptr)
	{
		SpawnSphere(Suite, TEXT("Slope_SunkBall"), Ramp30->GetActorLocation() + FVector(150.0, 0.0, 0.0) + 100.0 * Ramp30->GetActorUpVector() - FVector(0.0, 0.0, 20.0), Rolled);
	}
	// A ball 100 cm above the floor that ignores what the floor is: it would fall through it, so it has no ground.
	AActor* const Ghost = SpawnSphere(Suite, TEXT("Ghost_Ball"), FVector(600.0, 900.0, 150.0), Rolled);
	UPrimitiveComponent* const FloorBody = Floor != nullptr ? Cast<UPrimitiveComponent>(Floor->GetRootComponent()) : nullptr;
	UPrimitiveComponent* const GhostBody = Ghost != nullptr ? Cast<UPrimitiveComponent>(Ghost->GetRootComponent()) : nullptr;
	if (FloorBody != nullptr && GhostBody != nullptr)
	{
		GhostBody->SetCollisionResponseToChannel(FloorBody->GetCollisionObjectType(), ECR_Ignore);
	}
	// Bodies with chosen collision, on actors whose root is a procedural mesh.
	auto SpawnProcedural = [this, Suite](const TCHAR* Name, const FVector& Location) -> UProceduralMeshComponent*
	{
		AActor* const Actor = Spawn(Suite, Name, Location, {}, AActor::StaticClass());
		if (Actor == nullptr)
		{
			return nullptr;
		}
		UProceduralMeshComponent* const Body = NewObject<UProceduralMeshComponent>(Actor, TEXT("Body"));
		Body->bUseAsyncCooking = false;
		Actor->SetRootComponent(Body);
		Body->SetWorldLocation(Location);
		Body->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Body->RegisterComponent();
		return Body;
	};
	// A 100 cm box of complex collision used as simple, resting on the floor: component sweeps skip such shapes.
	if (UProceduralMeshComponent* const ComplexBox = SpawnProcedural(TEXT("Complex_Box"), FVector(300.0, -600.0, 50.0)))
	{
		ComplexBox->bUseComplexAsSimpleCollision = true;
		const TArray<int32> Faces = { 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5 };
		ComplexBox->CreateMeshSection(0, BoxCorners(FVector(-50.0), FVector(50.0)), Faces, {}, {}, {}, {}, /*bCreateCollision=*/true);
	}
	// One body with a floor and a wall, high above everything else: a crate 5 cm above its floor, 1 cm into its wall.
	if (UProceduralMeshComponent* const Room = SpawnProcedural(TEXT("Room"), FVector(3000.0, -3000.0, 500.0)))
	{
		Room->bUseComplexAsSimpleCollision = false;
		Room->AddCollisionConvexMesh(BoxCorners(FVector(-150.0, -150.0, -10.0), FVector(150.0, 150.0, 0.0)));
		Room->AddCollisionConvexMesh(BoxCorners(FVector(49.0, -150.0, 0.0), FVector(69.0, 150.0, 200.0)));
	}
	SpawnBox(Suite, TEXT("Wall_Crate"), FVector(3000.0, -3000.0, 555.0));
	// A character sunk 10 cm into the floor, its gravity tilted 60 degrees: to its movement the level floor is a 60
	// degree slope, too steep to walk.
	if (ACharacter* const Tilted = Cast<ACharacter>(Spawn(Suite, TEXT("Character_Sunk"), FVector(-900.0, 900.0, 78.0), {}, ACharacter::StaticClass())))
	{
		// Spawning moves a character out of what it would start in, so sink it after.
		Tilted->SetActorLocation(FVector(-900.0, 900.0, 78.0));
		Tilted->GetCharacterMovement()->SetGravityDirection(FVector(FMath::Sin(FMath::DegreesToRadians(60.0)), 0.0, -FMath::Cos(FMath::DegreesToRadians(60.0))));
	}
	// A player whose pawn stands on the floor, viewed by a camera 300 cm above its head.
	ACharacter* const Viewed = Cast<ACharacter>(Spawn(Suite, TEXT("Viewed_Pawn"), FVector(-900.0, -900.0, 88.0), {}, ACharacter::StaticClass()));
	APlayerController* const Player = Cast<APlayerController>(Spawn(Suite, TEXT("Viewer"), FVector::ZeroVector, {}, APlayerController::StaticClass()));
	AActor* const Overhead = Spawn(Suite, TEXT("Overhead_Camera"), FVector(-900.0, -900.0, 476.0), {}, ACameraActor::StaticClass());
	if (Viewed != nullptr && Player != nullptr && Overhead != nullptr)
	{
		Viewed->GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		Player->Possess(Viewed);
		Player->SetViewTarget(Overhead);
	}
	// A crate standing on one edge: its lowest point is the edge, 70.7 cm below its centre.
	SpawnBox(Suite, TEXT("Tilted_Crate"), FVector(-600.0, 0.0, 70.71), FVector::OneVector, FRotator(0.0, 0.0, 45.0));
	// A crate on the floor leaning on a wall that reaches 1 cm into it: the wall is touched, not stood on.
	SpawnBox(Suite, TEXT("Leaning_Crate"), FVector(-300.0, -600.0, 50.0));
	SpawnBox(Suite, TEXT("Side_Wall"), FVector(-201.0, -600.0, 100.0), FVector(1.0, 1.0, 2.0));
	// Crates sunk 20 cm into the floor, one square and one turned: their bottoms are 20 cm under its top.
	SpawnBox(Suite, TEXT("Sunk_Crate"), FVector(-600.0, 600.0, 30.0));
	SpawnBox(Suite, TEXT("Sunk_TurnedCrate"), FVector(-600.0, 300.0, 30.0 + 50.0 * (FMath::Sqrt(2.0) - 1.0)), FVector::OneVector, FRotator(0.0, 30.0, 45.0));
	// Just steeper than the engine's 44.765 degree walkable angle (it rounds to 45), and a gentle slope whose surface says
	// it is unwalkable.
	SpawnBox(Suite, TEXT("Ramp45"), FVector(0.0, 7000.0, -50.0), FVector(5.0, 5.0, 1.0), FRotator(0.0, 0.0, 45.2));
	AActor* const Marked = SpawnBox(Suite, TEXT("Ramp30_Unwalkable"), FVector(0.0, 9000.0, -50.0), FVector(5.0, 5.0, 1.0), FRotator(0.0, 0.0, 30.0));
	if (UPrimitiveComponent* const MarkedSurface = Marked != nullptr ? Cast<UPrimitiveComponent>(Marked->GetRootComponent()) : nullptr)
	{
		MarkedSurface->SetWalkableSlopeOverride(FWalkableSlopeOverride(WalkableSlope_Unwalkable, 0.0f));
	}
	// A character whose capsule axis is 20 cm past the floor's edge at x = 1000, its rounded bottom (radius 34, half
	// height 88) resting 2 cm above the edge as character movement keeps it: the cap meets the edge 34 - sqrt(34^2 - 20^2)
	// = 6.5 cm above its lowest point.
	const double CapLift = 34.0 - FMath::Sqrt(34.0 * 34.0 - 20.0 * 20.0);
	ACharacter* const OnLedge = Cast<ACharacter>(Spawn(Suite, TEXT("Character_OnLedge"), FVector(1020.0, 0.0, 88.0 + 2.0 - CapLift), {}, ACharacter::StaticClass()));
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	FPlayCheckSceneGroundQuery Crates;
	Crates.NamePattern = TEXT("Crate_");
	const FPlayCheckSceneGround Ground = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Crates));
	TEST_ASSERT_EQUAL_INT(TEXT("every crate probed"), Ground.Entries.Num(), 3);

	const FPlayCheckSceneGroundEntry* const Resting = FindNamed(Ground.Entries, TEXT("Crate_Resting"));
	TEST_ASSERT_TRUE(TEXT("resting crate listed"), Resting != nullptr);
	if (Resting != nullptr)
	{
		TEST_ASSERT_TRUE(TEXT("resting: has ground"), Resting->bHasGround);
		TEST_ASSERT_EQUAL_INT(TEXT("resting: bottom"), Resting->BottomZ, 0);
		TEST_ASSERT_EQUAL_INT(TEXT("resting: height 0"), Resting->HeightAboveGround.Get(-1), 0);
		TEST_ASSERT_TRUE(TEXT("resting: grounded"), Resting->bGrounded);
		TEST_ASSERT_EQUAL_INT(TEXT("resting: flat"), Resting->SlopeDegrees.Get(-1), 0);
		TEST_ASSERT_TRUE(TEXT("resting: walkable"), Resting->bWalkable.Get(false));
		TEST_ASSERT_TRUE(TEXT("resting: on the floor"), Resting->Ground.IsSet() && Resting->Ground->Name == TEXT("Floor"));
		TEST_ASSERT_TRUE(TEXT("resting: the ground blocks the channel"), Resting->Ground.IsSet() && Resting->Ground->bBlocking);
		TEST_ASSERT_FALSE(TEXT("not a character: no movement mode"), Resting->MovementMode.IsSet());
	}
	const FPlayCheckSceneGroundEntry* const Floating = FindNamed(Ground.Entries, TEXT("Crate_Floating"));
	TEST_ASSERT_TRUE(TEXT("floating crate listed"), Floating != nullptr);
	if (Floating != nullptr)
	{
		TEST_ASSERT_EQUAL_INT(TEXT("floating: 200 cm up"), Floating->HeightAboveGround.Get(-1), 200);
		TEST_ASSERT_FALSE(TEXT("floating: not grounded"), Floating->bGrounded);
	}
	const FPlayCheckSceneGroundEntry* const OffEdge = FindNamed(Ground.Entries, TEXT("Crate_OffEdge"));
	TEST_ASSERT_TRUE(TEXT("off-edge crate listed"), OffEdge != nullptr);
	if (OffEdge != nullptr)
	{
		TEST_ASSERT_FALSE(TEXT("off the edge: no ground"), OffEdge->bHasGround);
		TEST_ASSERT_FALSE(TEXT("off the edge: no height"), OffEdge->HeightAboveGround.IsSet());
		TEST_ASSERT_FALSE(TEXT("off the edge: not grounded"), OffEdge->bGrounded);
	}

	FPlayCheckSceneGroundQuery Balls;
	Balls.NamePattern = TEXT("Ball_");
	const FPlayCheckSceneGround BallGround = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Balls));
	TEST_ASSERT_EQUAL_INT(TEXT("every ball probed"), BallGround.Entries.Num(), 3);
	const FPlayCheckSceneGroundEntry* const BallResting = FindNamed(BallGround.Entries, TEXT("Ball_Resting"));
	TEST_ASSERT_TRUE(TEXT("rolled ball listed"), BallResting != nullptr);
	if (BallResting != nullptr)
	{
		TEST_ASSERT_EQUAL_INT(TEXT("rolled ball: its bottom, not its bounds' bottom"), BallResting->BottomZ, 0);
		TEST_ASSERT_EQUAL_INT(TEXT("rolled ball: resting, height 0"), BallResting->HeightAboveGround.Get(-1), 0);
		TEST_ASSERT_TRUE(TEXT("rolled ball: grounded"), BallResting->bGrounded);
		TEST_ASSERT_TRUE(TEXT("rolled ball: on the floor"), BallResting->Ground.IsSet() && BallResting->Ground->Name == TEXT("Floor"));
		TEST_ASSERT_EQUAL_INT(TEXT("rolled ball: flat floor"), BallResting->SlopeDegrees.Get(-1), 0);
	}
	const FPlayCheckSceneGroundEntry* const BallUp = FindNamed(BallGround.Entries, TEXT("Ball_Up"));
	TEST_ASSERT_EQUAL_INT(TEXT("rolled ball 100 cm up"), BallUp != nullptr ? BallUp->HeightAboveGround.Get(-1) : -1, 100);
	TEST_ASSERT_FALSE(TEXT("rolled ball in the air: not grounded"), BallUp == nullptr || BallUp->bGrounded);
	const FPlayCheckSceneGroundEntry* const BallSunk = FindNamed(BallGround.Entries, TEXT("Ball_Sunk"));
	TEST_ASSERT_EQUAL_INT(TEXT("rolled ball sunk 20 cm in"), BallSunk != nullptr ? BallSunk->HeightAboveGround.Get(1) : 1, -20);
	TEST_ASSERT_EQUAL_INT(TEXT("sunk ball: its bottom is 20 cm under the floor's top"), BallSunk != nullptr ? BallSunk->BottomZ : 1, -20);
	TEST_ASSERT_EQUAL_INT(TEXT("sunk ball: the ground point is on the floor's top"), BallSunk != nullptr && BallSunk->Ground.IsSet() ? static_cast<int32>(BallSunk->Ground->Location.Z) : 1, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("sunk ball: on flat ground"), BallSunk != nullptr ? BallSunk->SlopeDegrees.Get(-1) : -1, 0);
	TEST_ASSERT_TRUE(TEXT("sunk ball: the floor is what it is in"), BallSunk != nullptr && BallSunk->Ground.IsSet() && BallSunk->Ground->Name == TEXT("Floor"));

	FPlayCheckSceneGroundQuery SlopeSunk;
	SlopeSunk.Subject = TEXT("Slope_SunkBall");
	const FPlayCheckSceneGround InSlope = Expect(*this, UE::PlayCheckScene::ProbeGround(World, SlopeSunk));
	const FPlayCheckSceneGroundEntry* const SlopeBall = InSlope.Entries.Num() == 1 ? &InSlope.Entries[0] : nullptr;
	TEST_ASSERT_TRUE(TEXT("ball in a slope: the ramp is what it is in"), SlopeBall != nullptr && SlopeBall->Ground.IsSet() && SlopeBall->Ground->Name == TEXT("Ramp30"));
	TEST_ASSERT_EQUAL_INT(TEXT("ball in a slope: sunk 20 cm straight down, not the 17 along the normal"), SlopeBall != nullptr ? SlopeBall->HeightAboveGround.Get(1) : 1, -20);
	TEST_ASSERT_EQUAL_INT(TEXT("ball in a slope: the slope"), SlopeBall != nullptr ? SlopeBall->SlopeDegrees.Get(-1) : -1, 30);

	FPlayCheckSceneGroundQuery GhostProbe;
	GhostProbe.Subject = TEXT("Ghost_Ball");
	const FPlayCheckSceneGround UnderGhost = Expect(*this, UE::PlayCheckScene::ProbeGround(World, GhostProbe));
	TEST_ASSERT_TRUE(TEXT("the ghost ball ignores the floor"), FloorBody != nullptr && GhostBody != nullptr && GhostBody->GetCollisionResponseToChannel(FloorBody->GetCollisionObjectType()) == ECR_Ignore);
	TEST_ASSERT_TRUE(TEXT("a ball that ignores the floor has no ground"), UnderGhost.Entries.Num() == 1 && !UnderGhost.Entries[0].bHasGround);
	TEST_ASSERT_FALSE(TEXT("and no height"), UnderGhost.Entries.Num() == 1 && UnderGhost.Entries[0].HeightAboveGround.IsSet());

	FPlayCheckSceneGroundQuery Complex;
	Complex.Subject = TEXT("Complex_Box");
	const FPlayCheckSceneGround UnderComplex = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Complex));
	TEST_ASSERT_TRUE(TEXT("a body of complex collision used as simple still finds the floor"), UnderComplex.Entries.Num() == 1 && UnderComplex.Entries[0].bHasGround
		&& UnderComplex.Entries[0].Ground.IsSet() && UnderComplex.Entries[0].Ground->Name == TEXT("Floor"));
	TEST_ASSERT_EQUAL_INT(TEXT("complex box: resting, height 0"), UnderComplex.Entries.Num() == 1 ? UnderComplex.Entries[0].HeightAboveGround.Get(-1) : -1, 0);

	FPlayCheckSceneGroundQuery InRoom;
	InRoom.Subject = TEXT("Wall_Crate");
	const FPlayCheckSceneGround RoomGround = Expect(*this, UE::PlayCheckScene::ProbeGround(World, InRoom));
	TEST_ASSERT_TRUE(TEXT("a crate in a wall finds the floor of the same body"), RoomGround.Entries.Num() == 1 && RoomGround.Entries[0].Ground.IsSet()
		&& RoomGround.Entries[0].Ground->Name == TEXT("Room"));
	TEST_ASSERT_EQUAL_INT(TEXT("crate in the room's wall: 5 cm above its floor"), RoomGround.Entries.Num() == 1 ? RoomGround.Entries[0].HeightAboveGround.Get(-1) : -1, 5);
	TEST_ASSERT_EQUAL_INT(TEXT("crate in the room's wall: on its flat floor"), RoomGround.Entries.Num() == 1 ? RoomGround.Entries[0].SlopeDegrees.Get(-1) : -1, 0);

	FPlayCheckSceneGroundQuery SunkCharacter;
	SunkCharacter.Subject = TEXT("Character_Sunk");
	const FPlayCheckSceneGround UnderSunk = Expect(*this, UE::PlayCheckScene::ProbeGround(World, SunkCharacter));
	TEST_ASSERT_EQUAL_INT(TEXT("sunk character: 10 cm in"), UnderSunk.Entries.Num() == 1 ? UnderSunk.Entries[0].HeightAboveGround.Get(1) : 1, -10);
	TEST_ASSERT_FALSE(TEXT("sunk character: its movement says its tilted floor is too steep"), UnderSunk.Entries.Num() == 1 && UnderSunk.Entries[0].bWalkable.Get(true));

	FVector ViewLocation;
	FRotator ViewRotation;
	if (Player != nullptr)
	{
		Player->GetPlayerViewPoint(ViewLocation, ViewRotation);
	}
	TEST_ASSERT_TRUE(TEXT("the player views from the overhead camera"), Player != nullptr && Player->GetPawn() == Viewed && ViewLocation.Equals(FVector(-900.0, -900.0, 476.0), 0.1));
	FPlayCheckSceneGroundQuery UnderCamera;
	UnderCamera.Subject = TEXT("camera");
	const FPlayCheckSceneGround CameraGround = Expect(*this, UE::PlayCheckScene::ProbeGround(World, UnderCamera));
	TEST_ASSERT_TRUE(TEXT("under the camera: the floor, past the pawn it views"), CameraGround.Entries.Num() == 1 && CameraGround.Entries[0].Ground.IsSet()
		&& CameraGround.Entries[0].Ground->Name == TEXT("Floor"));
	TEST_ASSERT_EQUAL_INT(TEXT("under the camera: 476 cm up"), CameraGround.Entries.Num() == 1 ? CameraGround.Entries[0].HeightAboveGround.Get(-1) : -1, 476);
	FPlayCheckSceneGroundQuery PawnProbe;
	PawnProbe.Subject = TEXT("point:-900,-900,476");
	const FPlayCheckSceneGround UnderPoint = Expect(*this, UE::PlayCheckScene::ProbeGround(World, PawnProbe));
	TEST_ASSERT_TRUE(TEXT("from the same point, not the camera, the pawn's head is in the way"), UnderPoint.Entries.Num() == 1 && UnderPoint.Entries[0].Ground.IsSet()
		&& UnderPoint.Entries[0].Ground->Name == TEXT("Viewed_Pawn"));

	FPlayCheckSceneGroundQuery Tilted;
	Tilted.Subject = TEXT("Tilted_Crate");
	const FPlayCheckSceneGround OnEdge = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Tilted));
	TEST_ASSERT_EQUAL_INT(TEXT("crate on its edge: resting"), OnEdge.Entries.Num() == 1 ? OnEdge.Entries[0].HeightAboveGround.Get(-1) : -1, 0);
	TEST_ASSERT_TRUE(TEXT("crate on its edge: grounded"), OnEdge.Entries.Num() == 1 && OnEdge.Entries[0].bGrounded);

	FPlayCheckSceneGroundQuery Leaning;
	Leaning.Subject = TEXT("Leaning_Crate");
	const FPlayCheckSceneGround AgainstWall = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Leaning));
	TEST_ASSERT_TRUE(TEXT("a crate leaning on a wall stands on the floor"), AgainstWall.Entries.Num() == 1
		&& AgainstWall.Entries[0].Ground.IsSet() && AgainstWall.Entries[0].Ground->Name == TEXT("Floor"));
	TEST_ASSERT_EQUAL_INT(TEXT("leaning crate: resting, height 0"), AgainstWall.Entries.Num() == 1 ? AgainstWall.Entries[0].HeightAboveGround.Get(-1) : -1, 0);
	TEST_ASSERT_EQUAL_INT(TEXT("leaning crate: on flat ground, not the wall's face"), AgainstWall.Entries.Num() == 1 ? AgainstWall.Entries[0].SlopeDegrees.Get(-1) : -1, 0);

	FPlayCheckSceneGroundQuery Sunk;
	Sunk.NamePattern = TEXT("Sunk_");
	const FPlayCheckSceneGround SunkCrates = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Sunk));
	TEST_ASSERT_EQUAL_INT(TEXT("both sunk crates probed"), SunkCrates.Entries.Num(), 2);
	for (const FPlayCheckSceneGroundEntry& Entry : SunkCrates.Entries)
	{
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s: sunk 20 cm"), *Entry.Name), Entry.HeightAboveGround.Get(1), -20);
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s: bottom 20 cm under the floor's top"), *Entry.Name), Entry.BottomZ, -20);
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s: ground point on the floor's top"), *Entry.Name), Entry.Ground.IsSet() ? static_cast<int32>(Entry.Ground->Location.Z) : 1, 0);
		TEST_ASSERT_EQUAL_INT(*FString::Printf(TEXT("%s: on flat ground"), *Entry.Name), Entry.SlopeDegrees.Get(-1), 0);
	}

	FPlayCheckSceneGroundQuery Ledge;
	Ledge.Subject = TEXT("Character_OnLedge");
	const FPlayCheckSceneGround AtLedge = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Ledge));
	TEST_ASSERT_TRUE(TEXT("the character spawned"), OnLedge != nullptr);
	TEST_ASSERT_TRUE(TEXT("a character on a ledge has ground"), AtLedge.Entries.Num() == 1 && AtLedge.Entries[0].bHasGround
		&& AtLedge.Entries[0].Ground.IsSet() && AtLedge.Entries[0].Ground->Name == TEXT("Floor"));
	TEST_ASSERT_EQUAL_INT(TEXT("on a ledge: 2 cm up, as movement floats it"), AtLedge.Entries.Num() == 1 ? AtLedge.Entries[0].HeightAboveGround.Get(-1) : -1, 2);
	TEST_ASSERT_TRUE(TEXT("on a ledge: grounded"), AtLedge.Entries.Num() == 1 && AtLedge.Entries[0].bGrounded);
	TEST_ASSERT_TRUE(TEXT("a character reports its movement mode"), AtLedge.Entries.Num() == 1 && AtLedge.Entries[0].MovementMode.IsSet());

	FPlayCheckSceneGroundQuery Point;
	Point.Subject = TEXT("point:500,500,400");
	const FPlayCheckSceneGround AbovePoint = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Point));
	TEST_ASSERT_TRUE(TEXT("a point subject is one entry"), AbovePoint.Entries.Num() == 1);
	TEST_ASSERT_EQUAL_INT(TEXT("a point's height is from the point itself"), AbovePoint.Entries.Num() == 1 ? AbovePoint.Entries[0].HeightAboveGround.Get(-1) : -1, 400);

	Point.Subject = TEXT("point:0,3000,500");
	const FPlayCheckSceneGround Gentle = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Point));
	TEST_ASSERT_EQUAL_INT(TEXT("30 degree ramp slope"), Gentle.Entries.Num() == 1 ? Gentle.Entries[0].SlopeDegrees.Get(-1) : -1, 30);
	TEST_ASSERT_TRUE(TEXT("30 degrees is walkable"), Gentle.Entries.Num() == 1 && Gentle.Entries[0].bWalkable.Get(false));
	TEST_ASSERT_EQUAL_INT(TEXT("the engine's walkable angle"), Gentle.Entries.Num() == 1 ? Gentle.Entries[0].WalkableFloorAngle : -1, 45);

	Point.Subject = TEXT("point:0,5000,500");
	const FPlayCheckSceneGround Steep = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Point));
	TEST_ASSERT_EQUAL_INT(TEXT("60 degree ramp slope"), Steep.Entries.Num() == 1 ? Steep.Entries[0].SlopeDegrees.Get(-1) : -1, 60);
	TEST_ASSERT_FALSE(TEXT("60 degrees is too steep"), Steep.Entries.Num() == 1 && Steep.Entries[0].bWalkable.Get(true));

	Point.Subject = TEXT("point:0,7000,500");
	const FPlayCheckSceneGround JustTooSteep = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Point));
	TEST_ASSERT_EQUAL_INT(TEXT("45.2 degrees reads as 45"), JustTooSteep.Entries.Num() == 1 ? JustTooSteep.Entries[0].SlopeDegrees.Get(-1) : -1, 45);
	TEST_ASSERT_FALSE(TEXT("but is steeper than 44.765, so not walkable"), JustTooSteep.Entries.Num() == 1 && JustTooSteep.Entries[0].bWalkable.Get(true));

	Point.Subject = TEXT("point:0,9000,500");
	const FPlayCheckSceneGround Overridden = Expect(*this, UE::PlayCheckScene::ProbeGround(World, Point));
	TEST_ASSERT_EQUAL_INT(TEXT("the marked ramp is 30 degrees"), Overridden.Entries.Num() == 1 ? Overridden.Entries[0].SlopeDegrees.Get(-1) : -1, 30);
	TEST_ASSERT_FALSE(TEXT("but its surface says unwalkable"), Overridden.Entries.Num() == 1 && Overridden.Entries[0].bWalkable.Get(true));
}

void UPlayCheckSceneTraceTest_ListsWhoABlastReaches::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Dummy_Near"), FVector(200.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Dummy_Far"), FVector(900.0, 0.0, 0.0));
	// In line behind the near dummy, as the grenade range's dummies stand.
	SpawnBox(Suite, TEXT("Dummy_Behind"), FVector(420.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Dummy_Covered"), FVector(0.0, -400.0, 0.0));
	SpawnBox(Suite, TEXT("Wall"), FVector(0.0, -200.0, 0.0), FVector(3.0, 0.2, 3.0));
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	FPlayCheckSceneOverlapQuery Blast;
	Blast.Center = TEXT("point:0,0,0");
	Blast.Radius = 500.0;
	Blast.NamePattern = TEXT("Dummy_");
	Blast.bCheckLineOfSight = true;
	const FPlayCheckSceneOverlap Reached = Expect(*this, UE::PlayCheckScene::OverlapScene(World, Blast));
	TEST_ASSERT_EQUAL_STRING(TEXT("inside the radius, nearest bounds first"), FString::JoinBy(Reached.Actors, TEXT(","), [](const FPlayCheckSceneOverlapEntry& Entry) { return Entry.Name; }),
		TEXT("Dummy_Near,Dummy_Covered,Dummy_Behind"));
	if (Reached.Actors.Num() == 3)
	{
		const FPlayCheckSceneOverlapEntry& Near = Reached.Actors[0];
		TEST_ASSERT_EQUAL_INT(TEXT("near: bounds distance"), Near.BoundsDistance, 150);
		TEST_ASSERT_EQUAL_INT(TEXT("near: pivot distance"), Near.Distance, 200);
		TEST_ASSERT_TRUE(TEXT("near: its component is named"), Near.Components.Num() == 1);
		TEST_ASSERT_TRUE(TEXT("near: in the open"), Near.Sight.IsSet() && Near.Sight->bVisible && Near.Sight->VisibleFraction == 1.0);
		const FPlayCheckSceneOverlapEntry& Covered = Reached.Actors[1];
		TEST_ASSERT_EQUAL_INT(TEXT("covered: bounds distance"), Covered.BoundsDistance, 350);
		TEST_ASSERT_TRUE(TEXT("covered: the wall shields it"), Covered.Sight.IsSet() && !Covered.Sight->bVisible);
		TEST_ASSERT_EQUAL_STRING(TEXT("covered: by the wall"), Covered.Sight.IsSet() ? Covered.Sight->BlockedByName.Get(TEXT("")) : FString(), TEXT("Wall"));
		const FPlayCheckSceneOverlapEntry& Behind = Reached.Actors[2];
		TEST_ASSERT_TRUE(TEXT("behind: the near dummy hides it, by default"), Behind.Sight.IsSet() && !Behind.Sight->bVisible);
		TEST_ASSERT_EQUAL_STRING(TEXT("behind: and is named as the blocker"), Behind.Sight.IsSet() ? Behind.Sight->BlockedByName.Get(TEXT("")) : FString(), TEXT("Dummy_Near"));
	}

	FPlayCheckSceneOverlapQuery SceneryOnly = Blast;
	SceneryOnly.bIgnoreOtherTargets = true;
	const FPlayCheckSceneOverlap Cover = Expect(*this, UE::PlayCheckScene::OverlapScene(World, SceneryOnly));
	const FPlayCheckSceneOverlapEntry* const BehindIgnoring = FindNamed(Cover.Actors, TEXT("Dummy_Behind"));
	TEST_ASSERT_TRUE(TEXT("IgnoreOtherTargets: the dummy behind is reached"), BehindIgnoring != nullptr && BehindIgnoring->Sight.IsSet() && BehindIgnoring->Sight->VisibleFraction == 1.0);
	const FPlayCheckSceneOverlapEntry* const CoveredIgnoring = FindNamed(Cover.Actors, TEXT("Dummy_Covered"));
	TEST_ASSERT_TRUE(TEXT("IgnoreOtherTargets: the wall still covers"), CoveredIgnoring != nullptr && CoveredIgnoring->Sight.IsSet() && !CoveredIgnoring->Sight->bVisible);

	FPlayCheckSceneSightQuery Sight;
	Sight.From = TEXT("point:0,0,0");
	Sight.NamePattern = TEXT("Dummy_Behind");
	const FPlayCheckSceneSight Alone = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(World, Sight));
	TEST_ASSERT_TRUE(TEXT("a non-target in the way still blocks, with IgnoreOtherTargets or not"), Alone.Targets.Num() == 1 && !Alone.Targets[0].Sight.bVisible);
	Sight.bIgnoreOtherTargets = true;
	const FPlayCheckSceneSight AloneIgnoring = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(World, Sight));
	TEST_ASSERT_TRUE(TEXT("IgnoreOtherTargets only ignores matching actors"), AloneIgnoring.Targets.Num() == 1 && !AloneIgnoring.Targets[0].Sight.bVisible);
	Sight.NamePattern = TEXT("Dummy_");
	const FPlayCheckSceneSight AllIgnoring = Expect(*this, UE::PlayCheckScene::CheckLineOfSight(World, Sight));
	const FPlayCheckSceneSightTarget* const BehindInAll = FindNamed(AllIgnoring.Targets, TEXT("Dummy_Behind"));
	TEST_ASSERT_TRUE(TEXT("CheckLineOfSight with IgnoreOtherTargets sees past the other dummy"), BehindInAll != nullptr && BehindInAll->Sight.bVisible);

	FPlayCheckSceneOverlapQuery Box = Blast;
	Box.Shape = EPlayCheckSceneOverlapShape::Box;
	Box.Extent = FVector(250.0, 50.0, 50.0);
	Box.bCheckLineOfSight = false;
	const FPlayCheckSceneOverlap InBox = Expect(*this, UE::PlayCheckScene::OverlapScene(World, Box));
	TEST_ASSERT_TRUE(TEXT("the box holds only the near dummy"), InBox.Actors.Num() == 1 && InBox.Actors[0].Name == TEXT("Dummy_Near"));
	TEST_ASSERT_TRUE(TEXT("no sight check unless asked"), InBox.Actors.Num() == 1 && !InBox.Actors[0].Sight.IsSet());

	// The near dummy's top is at z = 50. A tall capsule centred 300 cm above it reaches down to it; a ball of the
	// same radius there does not.
	FPlayCheckSceneOverlapQuery Tall = Blast;
	Tall.Center = TEXT("point:200,0,300");
	Tall.Shape = EPlayCheckSceneOverlapShape::Capsule;
	Tall.Radius = 60.0;
	Tall.HalfHeight = 300.0;
	Tall.bCheckLineOfSight = false;
	const FPlayCheckSceneOverlap InTall = Expect(*this, UE::PlayCheckScene::OverlapScene(World, Tall));
	TEST_ASSERT_TRUE(TEXT("a tall capsule reaches the dummy below it"), InTall.Actors.Num() == 1 && InTall.Actors[0].Name == TEXT("Dummy_Near"));
	FPlayCheckSceneOverlapQuery Ball = Tall;
	Ball.Shape = EPlayCheckSceneOverlapShape::Sphere;
	TEST_ASSERT_EQUAL_INT(TEXT("a ball of its radius does not"), Expect(*this, UE::PlayCheckScene::OverlapScene(World, Ball)).Actors.Num(), 0);
	// Shape=Capsule with only a Radius: the default HalfHeight is that Radius, not an error.
	FPlayCheckSceneOverlapQuery RadiusOnly;
	RadiusOnly.Center = TEXT("point:200,0,100");
	RadiusOnly.Shape = EPlayCheckSceneOverlapShape::Capsule;
	RadiusOnly.Radius = 60.0;
	RadiusOnly.NamePattern = TEXT("Dummy_");
	const FPlayCheckSceneOverlap InRadiusOnly = Expect(*this, UE::PlayCheckScene::OverlapScene(World, RadiusOnly));
	TEST_ASSERT_TRUE(TEXT("a capsule with only a Radius runs"), InRadiusOnly.Actors.Num() == 1 && InRadiusOnly.Actors[0].Name == TEXT("Dummy_Near"));
	FPlayCheckSceneOverlapQuery Defaults;
	Defaults.Center = TEXT("point:0,0,0");
	Defaults.Shape = EPlayCheckSceneOverlapShape::Capsule;
	Expect(*this, UE::PlayCheckScene::OverlapScene(World, Defaults));

	FPlayCheckSceneOverlapQuery FromDummy = Blast;
	FromDummy.Center = TEXT("Dummy_Near");
	const FPlayCheckSceneOverlap AroundNear = Expect(*this, UE::PlayCheckScene::OverlapScene(World, FromDummy));
	TEST_ASSERT_TRUE(TEXT("the centre's own actor is left out"), FindNamed(AroundNear.Actors, TEXT("Dummy_Near")) == nullptr);
	TEST_ASSERT_TRUE(TEXT("the covered dummy is within 500 cm of it"), FindNamed(AroundNear.Actors, TEXT("Dummy_Covered")) != nullptr);
	FromDummy.bIncludeCenterActor = true;
	const FPlayCheckSceneOverlap WithSelf = Expect(*this, UE::PlayCheckScene::OverlapScene(World, FromDummy));
	TEST_ASSERT_TRUE(TEXT("unless asked for, first"), WithSelf.Actors.Num() > 0 && WithSelf.Actors[0].Name == TEXT("Dummy_Near"));
	TEST_ASSERT_TRUE(TEXT("with no sight check on itself"), WithSelf.Actors.Num() > 0 && !WithSelf.Actors[0].Sight.IsSet());
}

void UPlayCheckSceneTraceTest_RejectsBadQueries::RunTest_Implementation(UModularTestSuite* Suite)
{
	using namespace UE::PlayCheckSceneTests::Trace;
	SpawnBox(Suite, TEXT("Box"), FVector(300.0, 0.0, 0.0));
	FlushPhysics(Suite);
	UWorld& World = *Suite->GetTestWorld();

	FPlayCheckSceneTraceQuery Trace = LineQuery(TEXT("point:0,0,0"), TEXT(""));
	Trace.MaxHits = 0;
	TEST_ASSERT_TRUE(TEXT("MaxHits 0"), ErrorOf(UE::PlayCheckScene::TraceScene(World, Trace)).Contains(TEXT("MaxHits")));
	Trace = LineQuery(TEXT("point:0,0,0"), TEXT(""));
	Trace.Radius = -1.0;
	TEST_ASSERT_TRUE(TEXT("negative Radius"), ErrorOf(UE::PlayCheckScene::TraceScene(World, Trace)).Contains(TEXT("Radius")));
	TEST_ASSERT_TRUE(TEXT("From none"), ErrorOf(UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("none"), TEXT("")))).Contains(TEXT("none")));
	TEST_ASSERT_TRUE(TEXT("unknown To actor"), ErrorOf(UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("point:0,0,0"), TEXT("NoSuchActor")))).StartsWith(TEXT("To:")));
	TEST_ASSERT_TRUE(TEXT("To at From"), ErrorOf(UE::PlayCheckScene::TraceScene(World, LineQuery(TEXT("point:0,0,0"), TEXT("point:0,0,0")))).Contains(TEXT("same place")));

	FPlayCheckSceneSightQuery Sight;
	Sight.From = TEXT("point:0,0,0");
	Sight.MaxTargets = 500;
	TEST_ASSERT_TRUE(TEXT("MaxTargets too high"), ErrorOf(UE::PlayCheckScene::CheckLineOfSight(World, Sight)).Contains(TEXT("MaxTargets")));

	FPlayCheckSceneGroundQuery Ground;
	Ground.Subject = TEXT("none");
	TEST_ASSERT_TRUE(TEXT("ground under none"), ErrorOf(UE::PlayCheckScene::ProbeGround(World, Ground)).Contains(TEXT("none")));

	FPlayCheckSceneOverlapQuery Capsule;
	Capsule.Center = TEXT("point:0,0,0");
	Capsule.Shape = EPlayCheckSceneOverlapShape::Capsule;
	Capsule.Radius = 100.0;
	Capsule.HalfHeight = 50.0;
	TEST_ASSERT_TRUE(TEXT("capsule shorter than wide"), ErrorOf(UE::PlayCheckScene::OverlapScene(World, Capsule)).Contains(TEXT("HalfHeight")));
	FPlayCheckSceneOverlapQuery Flat = Capsule;
	Flat.Shape = EPlayCheckSceneOverlapShape::Box;
	Flat.Extent = FVector(0.0, 10.0, 10.0);
	TEST_ASSERT_TRUE(TEXT("flat box"), ErrorOf(UE::PlayCheckScene::OverlapScene(World, Flat)).Contains(TEXT("Extent")));
}

void UPlayCheckSceneTraceTest_ConsoleWritesFile::RunTest_Implementation(UModularTestSuite* Suite)
{
	SpawnBox(Suite, TEXT("Dummy_Console"), FVector(100.0, 0.0, 0.0));
	SpawnBox(Suite, TEXT("Dummy_Second"), FVector(-100.0, 0.0, 0.0));
	FlushPhysics(Suite);
	using namespace UE::PlayCheckSceneTests::Trace;
	// Only the files these commands say they wrote, not whatever else is in the folder.
	FTraceFileCapture Capture;
	GLog->AddOutputDevice(&Capture);

	// Two commands in the same frame: each keeps its own file, rather than the second replacing the first.
	FOutputDeviceNull Output;
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.overlap Center=point:0,0,0 Radius=300 NamePattern=Dummy_Console CheckLineOfSight=1"), Output, Suite->GetTestWorld());
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.overlap Center=point:0,0,0 Radius=300 NamePattern=Dummy_Second"), Output, Suite->GetTestWorld());
	// A quoted value, as an actor label with a space needs: the console keeps the quotes, the command drops them.
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("scene.overlap Center=\"point:0,0,0\" Radius=300 NamePattern=\"Dummy_Second\" MaxActors=7"), Output, Suite->GetTestWorld());

	GLog->RemoveOutputDevice(&Capture);

	TEST_ASSERT_EQUAL_INT(TEXT("each command logs the file it wrote"), Capture.Paths.Num(), 3);
	TMap<FString, FString> NewTexts;
	for (const FString& Path : Capture.Paths)
	{
		FString Text;
		if (FFileHelper::LoadFileToString(Text, *Path))
		{
			NewTexts.Add(Path, MoveTemp(Text));
		}
	}
	TEST_ASSERT_EQUAL_INT(TEXT("three different files, all there"), NewTexts.Num(), 3);
	FString FirstText;
	FString SecondText;
	FString QuotedText;
	for (const TPair<FString, FString>& Pair : NewTexts)
	{
		if (Pair.Value.Contains(TEXT("\"name\":\"Dummy_Console\"")))
		{
			FirstText = Pair.Value;
		}
		else if (Pair.Value.Contains(TEXT("\"name\":\"Dummy_Second\"")))
		{
			(Pair.Value.Contains(TEXT("\"maxActors\":7")) ? QuotedText : SecondText) = Pair.Value;
		}
	}
	TEST_ASSERT_FALSE(TEXT("quoted values are read without their quotes"), QuotedText.IsEmpty());
	TEST_ASSERT_FALSE(TEXT("scene.overlap wrote the first file"), FirstText.IsEmpty());
	TEST_ASSERT_TRUE(TEXT("the first file has its sight check"), FirstText.Contains(TEXT("\"visibleFraction\":1")));
	TEST_ASSERT_FALSE(TEXT("the second command in the same frame kept its own file"), SecondText.IsEmpty());
	for (const TPair<FString, FString>& Pair : NewTexts)
	{
		IFileManager::Get().Delete(*Pair.Key);
	}
}
