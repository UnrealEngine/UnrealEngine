// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/Navigation/NavigationTypes.h"
#include "CollisionQueryParams.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EntityEQSTestUtils.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Trace.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace UE::EntityEQS::Tests
{
	/**
	 * Runs TraceTest on Item with Querier as the querier context.
	 * @return False when the instance could not be built; otherwise bOutItemKept tells whether the item passed the filter.
	 */
	bool RunTraceOnItem(UWorld& World, const UEnvQueryTest& TraceTest, verse::entity& Querier, verse::entity& Item, bool& bOutItemKept)
	{
		FEnvQueryInstance Instance;
		Instance.World = &World;
		if (!InitInstance(Instance, &Querier, UEnvQueryItemType_Entity::StaticClass(), { &Item }))
		{
			return false;
		}
		CacheQuerierContext(Instance);

		TraceTest.RunTest(Instance);
		bOutItemKept = Instance.Items[0].IsValid();
		return true;
	}

	/**
	 * Runs Generator, then ScoreTest, for Owner as the querier.
	 * @return False when the generated items could not be prepared for the test; otherwise the point and raw score of every item.
	 */
	bool RunGridAndDistance(UWorld& World, UObject& Owner, const UEnvQueryGenerator& Generator, const UEnvQueryTest& ScoreTest, TArray<FVector>& OutPoints, TArray<float>& OutScores)
	{
		FEnvQueryInstance Instance;
		Instance.Owner = &Owner;
		Instance.World = &World;
		Instance.ItemType = UEnvQueryItemType_Point::StaticClass();
		Instance.ValueSize = static_cast<uint16>(sizeof(FNavLocation));
		Instance.Options.AddDefaulted();
		CacheQuerierContext(Instance);

		Generator.GenerateItems(Instance);
		if (!PrepareGeneratedItemsForTest(Instance))
		{
			return false;
		}
		ScoreTest.RunTest(Instance);

		const UEnvQueryItemType_Point* PointItemType = GetDefault<UEnvQueryItemType_Point>();
		if (!PointItemType)
		{
			return false;
		}

		for (int32 ItemIndex = 0; ItemIndex < Instance.Items.Num(); ItemIndex++)
		{
			OutPoints.Add(PointItemType->GetItemLocation(Instance.RawData.GetData() + Instance.Items[ItemIndex].DataOffset));
			OutScores.Add(Instance.ItemDetails[ItemIndex].TestResults[0]);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSQueryTraceIgnoresItemAndQuerierTest, "System.AI.EQS.Entity.Query.TraceIgnoresItemAndQuerier", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSQueryTraceIgnoresItemAndQuerierTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	const FVector ItemLocation = FVector::ZeroVector;
	const FVector QuerierLocation(8.0 * CubeHalfExtent, 0.0, 0.0);
	verse::entity* ItemCube = SpawnEntity(World, FTransform(ItemLocation), /*bWithCollision=*/true);
	verse::entity* QuerierCube = SpawnEntity(World, FTransform(QuerierLocation), /*bWithCollision=*/true);
	if (!ItemCube || !QuerierCube)
	{
		AddError(TEXT("Failed to spawn the item and querier cubes"));
		return false;
	}

	UEnvQueryTest_Trace* TraceTest = NewObject<UEnvQueryTest_Trace>(GetTransientPackage(), NAME_None, RF_Transient);
	TraceTest->TestPurpose = EEnvTestPurpose::Filter;
	TraceTest->FilterType = EEnvTestFilterType::Match;
	// Keep items whose trace hits nothing
	TraceTest->BoolValue.DefaultValue = false;

	// Without an ignore list, the line between the two centers is blocked by the item body on the test channel
	const ECollisionChannel TraceChannel = UEngineTypes::ConvertToCollisionChannel(TraceTest->TraceData.TraceChannel);
	const FCollisionQueryParams DefaultParams(SCENE_QUERY_STAT(EntityEQSTraceTest), false);
	TestTrue(TEXT("Without an ignore list, the trace channel hits the cube bodies"), World->LineTraceTestByChannel(QuerierLocation, ItemLocation, TraceChannel, DefaultParams));

	bool bItemKept = false;
	if (!RunTraceOnItem(*World, *TraceTest, *QuerierCube, *ItemCube, bItemKept))
	{
		AddError(TEXT("Failed to build the trace query instance"));
		return false;
	}
	TestTrue(TEXT("The item and querier bodies do not count as a hit"), bItemKept);

	verse::entity* BlockerCube = SpawnEntity(World, FTransform(0.5 * (ItemLocation + QuerierLocation)), /*bWithCollision=*/true);
	if (!BlockerCube)
	{
		AddError(TEXT("Failed to spawn the blocker cube"));
		return false;
	}

	bItemKept = true;
	if (!RunTraceOnItem(*World, *TraceTest, *QuerierCube, *ItemCube, bItemKept))
	{
		AddError(TEXT("Failed to build the trace query instance"));
		return false;
	}
	TestFalse(TEXT("A third cube between the item and the querier counts as a hit"), bItemKept);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSQueryGridAndDistanceMatchActorQuerierTest, "System.AI.EQS.Entity.Query.GridAndDistanceMatchActorQuerier", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSQueryGridAndDistanceMatchActorQuerierTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	const FTransform QuerierTransform(FRotator(0.0, 30.0, 0.0), FVector(100.0, 200.0, 300.0));
	verse::entity* EntityQuerier = SpawnEntity(World, QuerierTransform, /*bWithCollision=*/false);
	if (!EntityQuerier)
	{
		AddError(TEXT("Failed to spawn the querier entity"));
		return false;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AStaticMeshActor* ActorQuerier = World->SpawnActor<AStaticMeshActor>(QuerierTransform.GetLocation(), QuerierTransform.Rotator(), SpawnParameters);
	if (!ActorQuerier)
	{
		AddError(TEXT("Failed to spawn the querier actor"));
		return false;
	}
	TestTrue(TEXT("The querier actor is at the querier entity location"), ActorQuerier->GetActorLocation().Equals(QuerierTransform.GetLocation(), 0.01));

	UEnvQueryGenerator_SimpleGrid* Generator = NewObject<UEnvQueryGenerator_SimpleGrid>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->GridSize.DefaultValue = 200.0f;
	Generator->SpaceBetween.DefaultValue = 100.0f;
	Generator->ProjectionData.TraceMode = EEnvQueryTrace::None;

	UEnvQueryTest_Distance* DistanceTest = NewObject<UEnvQueryTest_Distance>(GetTransientPackage(), NAME_None, RF_Transient);
	DistanceTest->TestPurpose = EEnvTestPurpose::Score;

	TArray<FVector> EntityPoints;
	TArray<float> EntityScores;
	if (!RunGridAndDistance(*World, *EntityQuerier, *Generator, *DistanceTest, EntityPoints, EntityScores))
	{
		AddError(TEXT("Failed to run the query for the entity querier"));
		return false;
	}

	TArray<FVector> ActorPoints;
	TArray<float> ActorScores;
	if (!RunGridAndDistance(*World, *ActorQuerier, *Generator, *DistanceTest, ActorPoints, ActorScores))
	{
		AddError(TEXT("Failed to run the query for the actor querier"));
		return false;
	}

	// GridSize 200 and SpaceBetween 100 give a 5 x 5 grid
	TestEqual(TEXT("The entity querier gets the full grid"), EntityPoints.Num(), 25);
	TestEqual(TEXT("Both queriers get the same number of points"), EntityPoints.Num(), ActorPoints.Num());
	if (EntityPoints.Num() != ActorPoints.Num() || EntityScores.Num() != ActorScores.Num() || EntityPoints.Num() != EntityScores.Num())
	{
		AddError(TEXT("The two queries give result arrays of different sizes"));
		return false;
	}

	for (int32 ItemIndex = 0; ItemIndex < EntityPoints.Num(); ItemIndex++)
	{
		TestTrue(FString::Printf(TEXT("Point %d: entity %s equals actor %s"), ItemIndex, *EntityPoints[ItemIndex].ToString(), *ActorPoints[ItemIndex].ToString()),
			EntityPoints[ItemIndex].Equals(ActorPoints[ItemIndex], 0.01));
		TestTrue(FString::Printf(TEXT("Score %d: entity %f equals actor %f"), ItemIndex, EntityScores[ItemIndex], ActorScores[ItemIndex]),
			FMath::IsNearlyEqual(EntityScores[ItemIndex], ActorScores[ItemIndex], 0.01f));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
