// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EntityEQSTestUtils.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Generators/EnvQueryGenerator_EntitiesInRadius.h"
#include "Generators/EnvQueryGenerator_EntitiesWithComponent.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "TagComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"

namespace UE::EntityEQS::Tests
{
	/** Runs Generator for Owner as the querier and returns the generated entities in item order (null for a gone entity). */
	TArray<verse::entity*> RunEntityGenerator(UWorld& World, UObject& Owner, const UEnvQueryGenerator& Generator)
	{
		FEnvQueryInstance Instance;
		Instance.Owner = &Owner;
		Instance.World = &World;
		Instance.ItemType = UEnvQueryItemType_Entity::StaticClass();
		Instance.ValueSize = static_cast<uint16>(WeakPtrSize);
		Instance.Options.AddDefaulted();
		CacheQuerierContext(Instance);

		Generator.GenerateItems(Instance);

		TArray<verse::entity*> Entities;
		Entities.Reserve(Instance.Items.Num());
		for (const FEnvQueryItem& Item : Instance.Items)
		{
			Entities.Add(UEnvQueryItemType_Entity::GetValue(Instance.RawData.GetData() + Item.DataOffset));
		}
		return Entities;
	}

	bool HasDuplicates(const TArray<verse::entity*>& Entities)
	{
		TSet<verse::entity*> UniqueEntities;
		UniqueEntities.Append(Entities);
		return UniqueEntities.Num() != Entities.Num();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesInRadiusFindsBodiesInRadiusTest, "System.AI.EQS.Entity.Generators.EntitiesInRadius.FindsBodiesInRadius", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesInRadiusFindsBodiesInRadiusTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	verse::entity* QuerierCube = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/true);
	verse::entity* NearCube = SpawnEntity(World, FTransform(FVector(300.0, 0.0, 0.0)), /*bWithCollision=*/true);
	verse::entity* FarCube = SpawnEntity(World, FTransform(FVector(2000.0, 0.0, 0.0)), /*bWithCollision=*/true);
	verse::entity* NearEntityWithoutBody = SpawnEntity(World, FTransform(FVector(0.0, 100.0, 0.0)), /*bWithCollision=*/false);
	if (!QuerierCube || !NearCube || !FarCube || !NearEntityWithoutBody)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	UEnvQueryGenerator_EntitiesInRadius* Generator = NewObject<UEnvQueryGenerator_EntitiesInRadius>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->SearchRadius.DefaultValue = 500.0f;

	const TArray<verse::entity*> Entities = RunEntityGenerator(*World, *QuerierCube, *Generator);
	TestTrue(TEXT("The querier cube is found"), Entities.Contains(QuerierCube));
	TestTrue(TEXT("The cube at 300 is found"), Entities.Contains(NearCube));
	TestFalse(TEXT("The cube at 2000 is not found"), Entities.Contains(FarCube));
	TestFalse(TEXT("An entity without a body is not found"), Entities.Contains(NearEntityWithoutBody));
	TestFalse(TEXT("No entity is found twice"), HasDuplicates(Entities));
	TestFalse(TEXT("No generated item is null"), Entities.Contains(nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesInRadiusActorQuerierAndZeroRadiusTest, "System.AI.EQS.Entity.Generators.EntitiesInRadius.ActorQuerierAndZeroRadius", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesInRadiusActorQuerierAndZeroRadiusTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	verse::entity* Cube = SpawnEntity(World, FTransform(FVector(200.0, 0.0, 0.0)), /*bWithCollision=*/true);
	if (!Cube)
	{
		AddError(TEXT("Failed to spawn the cube entity"));
		return false;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	AStaticMeshActor* ActorQuerier = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
	if (!ActorQuerier)
	{
		AddError(TEXT("Failed to spawn the querier actor"));
		return false;
	}

	UEnvQueryGenerator_EntitiesInRadius* Generator = NewObject<UEnvQueryGenerator_EntitiesInRadius>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->SearchRadius.DefaultValue = 500.0f;

	const TArray<verse::entity*> Entities = RunEntityGenerator(*World, *ActorQuerier, *Generator);
	TestTrue(TEXT("An actor querier finds the cube through the root simulation"), Entities.Contains(Cube));

	Generator->SearchRadius.DefaultValue = 0.0f;
	const TArray<verse::entity*> ZeroRadiusEntities = RunEntityGenerator(*World, *ActorQuerier, *Generator);
	TestEqual(TEXT("A zero radius generates no item"), ZeroRadiusEntities.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesWithComponentFindsByComponentClassTest, "System.AI.EQS.Entity.Generators.EntitiesWithComponent.FindsByComponentClass", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesWithComponentFindsByComponentClassTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	verse::entity* FirstMeshEntity = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/true);
	verse::entity* SecondMeshEntity = SpawnEntity(World, FTransform(FVector(300.0, 0.0, 0.0)), /*bWithCollision=*/true);
	verse::entity* EntityWithoutMesh = SpawnEntity(World, FTransform(FVector(600.0, 0.0, 0.0)), /*bWithCollision=*/false);
	if (!FirstMeshEntity || !SecondMeshEntity || !EntityWithoutMesh)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	UEnvQueryGenerator_EntitiesWithComponent* Generator = NewObject<UEnvQueryGenerator_EntitiesWithComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->GenerateOnlyEntitiesInRadius.DefaultValue = false;

	Generator->ComponentClass = verse::mesh_component::StaticClass();
	const TArray<verse::entity*> MeshEntities = RunEntityGenerator(*World, *EntityWithoutMesh, *Generator);
	TestTrue(TEXT("mesh_component: the first mesh entity is found"), MeshEntities.Contains(FirstMeshEntity));
	TestTrue(TEXT("mesh_component: the second mesh entity is found"), MeshEntities.Contains(SecondMeshEntity));
	TestFalse(TEXT("mesh_component: the entity without a mesh is not found"), MeshEntities.Contains(EntityWithoutMesh));
	for (const verse::entity* Entity : MeshEntities)
	{
		if (!Entity)
		{
			AddError(TEXT("mesh_component: a generated item is null"));
			return false;
		}
		TestNotNull(FString::Printf(TEXT("mesh_component: %s has a mesh_component"), *GetNameSafe(Entity)), Entity->GetComponentByType<verse::mesh_component>());
	}

	Generator->ComponentClass = verse::transform_component::StaticClass();
	const TArray<verse::entity*> TransformEntities = RunEntityGenerator(*World, *EntityWithoutMesh, *Generator);
	TestTrue(TEXT("transform_component: the first mesh entity is found"), TransformEntities.Contains(FirstMeshEntity));
	TestTrue(TEXT("transform_component: the second mesh entity is found"), TransformEntities.Contains(SecondMeshEntity));
	TestTrue(TEXT("transform_component: the entity without a mesh is found"), TransformEntities.Contains(EntityWithoutMesh));
	TestFalse(TEXT("transform_component: no entity is found twice"), HasDuplicates(TransformEntities));

	Generator->ComponentClass = nullptr;
	TestEqual(TEXT("A null component class generates no item"), RunEntityGenerator(*World, *EntityWithoutMesh, *Generator).Num(), 0);

	Generator->ComponentClass = UObject::StaticClass();
	TestEqual(TEXT("A class that is not a component generates no item"), RunEntityGenerator(*World, *EntityWithoutMesh, *Generator).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesWithComponentRadiusFilterTest, "System.AI.EQS.Entity.Generators.EntitiesWithComponent.RadiusFilter", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesWithComponentRadiusFilterTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	verse::entity* Querier = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false);
	verse::entity* NearEntity = SpawnEntity(World, FTransform(FVector(300.0, 0.0, 0.0)), /*bWithCollision=*/false);
	verse::entity* FarEntity = SpawnEntity(World, FTransform(FVector(2000.0, 0.0, 0.0)), /*bWithCollision=*/false);
	if (!Querier || !NearEntity || !FarEntity)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	UEnvQueryGenerator_EntitiesWithComponent* Generator = NewObject<UEnvQueryGenerator_EntitiesWithComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->ComponentClass = verse::transform_component::StaticClass();
	Generator->SearchRadius.DefaultValue = 500.0f;

	Generator->GenerateOnlyEntitiesInRadius.DefaultValue = true;
	const TArray<verse::entity*> InRadiusEntities = RunEntityGenerator(*World, *Querier, *Generator);
	TestTrue(TEXT("Radius filter on: the querier is found"), InRadiusEntities.Contains(Querier));
	TestTrue(TEXT("Radius filter on: the entity at 300 is found"), InRadiusEntities.Contains(NearEntity));
	TestFalse(TEXT("Radius filter on: the entity at 2000 is not found"), InRadiusEntities.Contains(FarEntity));

	Generator->SearchRadius.DefaultValue = 0.0f;
	TestEqual(TEXT("Radius filter on: a zero radius generates no item"), RunEntityGenerator(*World, *Querier, *Generator).Num(), 0);

	Generator->SearchRadius.DefaultValue = -500.0f;
	TestEqual(TEXT("Radius filter on: a negative radius generates no item"), RunEntityGenerator(*World, *Querier, *Generator).Num(), 0);

	Generator->GenerateOnlyEntitiesInRadius.DefaultValue = false;
	const TArray<verse::entity*> AllEntities = RunEntityGenerator(*World, *Querier, *Generator);
	TestTrue(TEXT("Radius filter off: the querier is found"), AllEntities.Contains(Querier));
	TestTrue(TEXT("Radius filter off: the entity at 300 is found"), AllEntities.Contains(NearEntity));
	TestTrue(TEXT("Radius filter off: the entity at 2000 is found"), AllEntities.Contains(FarEntity));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesWithComponentSkipsEntityWithoutTransformTest, "System.AI.EQS.Entity.Generators.EntitiesWithComponent.SkipsEntityWithoutTransform", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesWithComponentSkipsEntityWithoutTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	const TSubclassOf<verse::component> TagComponentType = verse::tag_component::StaticClass();
	verse::entity* Querier = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false);
	verse::entity* EntityWithTransform = SpawnEntity(World, FTransform(FVector(300.0, 0.0, 0.0)), /*bWithCollision=*/false, { TagComponentType });
	verse::entity* EntityWithoutTransform = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false, { TagComponentType }, /*bWithTransform=*/false);
	if (!Querier || !EntityWithTransform || !EntityWithoutTransform)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	if (!EntityWithoutTransform->GetComponentByType<verse::tag_component>())
	{
		AddError(TEXT("The entity without a transform did not get its tag_component"));
		return false;
	}
	TestNull(TEXT("The entity without a transform has no transform_component"), EntityWithoutTransform->GetTransformComponent());

	UEnvQueryGenerator_EntitiesWithComponent* Generator = NewObject<UEnvQueryGenerator_EntitiesWithComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->ComponentClass = verse::tag_component::StaticClass();
	Generator->GenerateOnlyEntitiesInRadius.DefaultValue = false;

	const TArray<verse::entity*> Entities = RunEntityGenerator(*World, *Querier, *Generator);
	TestTrue(TEXT("Radius filter off: the entity with a transform is found"), Entities.Contains(EntityWithTransform));
	TestFalse(TEXT("Radius filter off: the entity without a transform is skipped"), Entities.Contains(EntityWithoutTransform));
	TestFalse(TEXT("Radius filter off: no generated item is null"), Entities.Contains(nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSGeneratorsDetachedEntityQuerierTest, "System.AI.EQS.Entity.Generators.DetachedEntityQuerier", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSGeneratorsDetachedEntityQuerierTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	const TSubclassOf<verse::component> TagComponentType = verse::tag_component::StaticClass();
	verse::entity* AttachedEntity = SpawnEntity(World, FTransform(FVector(100.0, 0.0, 0.0)), /*bWithCollision=*/true, { TagComponentType });
	verse::entity* DetachedQuerier = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/true, { TagComponentType });
	verse::entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (!AttachedEntity || !DetachedQuerier || !RootEntity)
	{
		AddError(TEXT("Failed to spawn the test entities"));
		return false;
	}

	if (!RootEntity->RemoveEntitiesNative({ DetachedQuerier }))
	{
		AddError(TEXT("Failed to detach the querier entity"));
		return false;
	}

	if (ASimulationEntity::GetSimulationEntity(DetachedQuerier) != nullptr)
	{
		AddError(TEXT("The detached querier still has a simulation entity"));
		return false;
	}

	UEnvQueryGenerator_EntitiesWithComponent* ComponentGenerator = NewObject<UEnvQueryGenerator_EntitiesWithComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	ComponentGenerator->ComponentClass = verse::tag_component::StaticClass();
	ComponentGenerator->GenerateOnlyEntitiesInRadius.DefaultValue = false;
	TestEqual(TEXT("EntitiesWithComponent: a detached entity querier generates no item"), RunEntityGenerator(*World, *DetachedQuerier, *ComponentGenerator).Num(), 0);

	UEnvQueryGenerator_EntitiesInRadius* RadiusGenerator = NewObject<UEnvQueryGenerator_EntitiesInRadius>(GetTransientPackage(), NAME_None, RF_Transient);
	RadiusGenerator->SearchRadius.DefaultValue = 500.0f;
	TestEqual(TEXT("EntitiesInRadius: a detached entity querier generates no item"), RunEntityGenerator(*World, *DetachedQuerier, *RadiusGenerator).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityEQSEntitiesWithComponentStaysInQuerierSimulationTest, "System.AI.EQS.Entity.Generators.EntitiesWithComponent.StaysInQuerierSimulation", UE::EntityEQS::Tests::TestFlags)
bool FEntityEQSEntitiesWithComponentStaysInQuerierSimulationTest::RunTest(const FString& Parameters)
{
	using namespace UE::EntityEQS::Tests;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	if (!World)
	{
		AddError(TEXT("Failed to create the test world"));
		return false;
	}

	const TSubclassOf<verse::component> TagComponentType = verse::tag_component::StaticClass();
	verse::entity* RootQuerier = SpawnEntity(World, FTransform::Identity, /*bWithCollision=*/false, { TagComponentType });
	verse::entity* RootEntity = ASimulationEntity::GetRootSimulationEntity(World);
	if (!RootQuerier || !RootEntity)
	{
		AddError(TEXT("Failed to spawn the root querier"));
		return false;
	}

	verse::simulation_entity* SubSimulation = NewObject<verse::simulation_entity>(RootEntity, NAME_None, RF_Transient);
	if (!RootEntity->AddEntitiesNative({ SubSimulation }))
	{
		AddError(TEXT("Failed to add the sub-simulation to the root simulation"));
		return false;
	}

	TArray<verse::entity*> SubEntities;
	for (int32 EntityIndex = 0; EntityIndex < 2; EntityIndex++)
	{
		verse::entity* SubEntity = NewObject<verse::entity>(SubSimulation, NAME_None, RF_Transient);
		if (verse::transform_component* TransformComponent = SubEntity->GetOrCreateComponentByType<verse::transform_component>())
		{
			TransformComponent->SetGlobalFTransform(FTransform(FVector(100.0 * (EntityIndex + 1), 0.0, 0.0)));
		}
		SubEntity->GetOrCreateComponentByType(TagComponentType);
		if (!SubSimulation->AddEntitiesNative({ SubEntity }))
		{
			AddError(TEXT("Failed to add an entity to the sub-simulation"));
			return false;
		}
		SubEntities.Add(SubEntity);
	}

	UEnvQueryGenerator_EntitiesWithComponent* Generator = NewObject<UEnvQueryGenerator_EntitiesWithComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Generator->ComponentClass = verse::tag_component::StaticClass();
	Generator->GenerateOnlyEntitiesInRadius.DefaultValue = false;

	const TArray<verse::entity*> RootEntities = RunEntityGenerator(*World, *RootQuerier, *Generator);
	TestTrue(TEXT("A root querier finds the root entity"), RootEntities.Contains(RootQuerier));
	TestFalse(TEXT("A root querier does not find the first sub-simulation entity"), RootEntities.Contains(SubEntities[0]));
	TestFalse(TEXT("A root querier does not find the second sub-simulation entity"), RootEntities.Contains(SubEntities[1]));

	const TArray<verse::entity*> SubQuerierEntities = RunEntityGenerator(*World, *SubEntities[0], *Generator);
	TestTrue(TEXT("A sub-simulation querier finds itself"), SubQuerierEntities.Contains(SubEntities[0]));
	TestTrue(TEXT("A sub-simulation querier finds its sibling"), SubQuerierEntities.Contains(SubEntities[1]));
	TestFalse(TEXT("A sub-simulation querier does not find the root entity"), SubQuerierEntities.Contains(RootQuerier));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
