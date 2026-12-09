// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Generators/EnvQueryGenerator_EntitiesInRadius.h"

#include "Collision/CollisionQuery.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Engine/Engine.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "Entity.h"
#include "EntityEQSGeneratorUtils.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "ExecutionEngine.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "PhysicsSceneComponent.h"
#include "SimulationEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryGenerator_EntitiesInRadius)

#define LOCTEXT_NAMESPACE "EnvQueryGenerator"

UEnvQueryGenerator_EntitiesInRadius::UEnvQueryGenerator_EntitiesInRadius(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ItemType = UEnvQueryItemType_Entity::StaticClass();

	SearchRadius.DefaultValue = 500.0f;
	SearchCenter = UEnvQueryContext_Querier::StaticClass();
}

void UEnvQueryGenerator_EntitiesInRadius::GenerateItems(FEnvQueryInstance& QueryInstance) const
{
	UObject* QueryOwner = QueryInstance.Owner.Get();
	if (QueryOwner == nullptr)
	{
		return;
	}

	// The query instance carries the world it runs in; the owner is only a fallback.
	UWorld* World = QueryInstance.World ? QueryInstance.World.Get() : GEngine->GetWorldFromContextObject(QueryOwner, EGetWorldErrorMode::LogAndReturnNull);
	if (World == nullptr)
	{
		return;
	}

	SearchRadius.BindData(QueryOwner, QueryInstance.QueryID);
	const float RadiusValue = SearchRadius.GetValue();
	if (RadiusValue <= 0.0f)
	{
		return;
	}

	TArray<FVector> ContextLocations;
	QueryInstance.PrepareContext(SearchCenter, ContextLocations);
	if (ContextLocations.IsEmpty())
	{
		return;
	}

	// Bodies of entities moved this frame are pushed to physics only at the end of the PrePhysics tick.
	UWorldExecutionSubsystem::FlushPhysicsTransforms(World);

	const FCollisionObjectQueryParams ObjectParams = ObjectTypes.IsEmpty()
		? FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects)
		: FCollisionObjectQueryParams(ObjectTypes);

	// Looked up rather than physics_scene_component::GetForEntity, which creates a scene. A null convertor is valid.
	verse::simulation_entity* Simulation = UE::EntityEQS::Private::FindQuerySimulationEntity(*QueryOwner, *World);
	if (Simulation == nullptr && Cast<verse::entity>(QueryOwner) != nullptr)
	{
		// An entity querier in no simulation searches nothing, as in EntitiesWithComponent.
		return;
	}

	verse::physics_scene_component* PhysicsScene = Simulation ? Simulation->GetComponentByType<verse::physics_scene_component>() : nullptr;
	ICollisionQueryActorConvertor* QueryConvertor = PhysicsScene ? PhysicsScene->GetQueryConvertor() : nullptr;
	if (!QueryConvertor)
	{
		// A sub-simulation can have no physics scene of its own: use the root's convertor, so overlaps with
		// actor-backed entities still resolve to their entities.
		verse::simulation_entity* RootSimulation = ASimulationEntity::GetRootSimulationEntity(World);
		verse::physics_scene_component* RootPhysicsScene = (RootSimulation && RootSimulation != Simulation)
			? RootSimulation->GetComponentByType<verse::physics_scene_component>()
			: nullptr;
		QueryConvertor = RootPhysicsScene ? RootPhysicsScene->GetQueryConvertor() : nullptr;
	}

	const FCollisionShape Sphere = FCollisionShape::MakeSphere(RadiusValue);
	const FCollisionQueryParams QueryParams(SCENE_QUERY_STAT(EntityEQSEntitiesInRadius), false);

	TArray<verse::entity*> MatchingEntities;
	TSet<const verse::entity*> SeenEntities;
	TArray<FOverlapResult> Hits;
	for (const FVector& Location : ContextLocations)
	{
		Hits.Reset();
		World->OverlapMultiByObjectType(Hits, Location, FQuat::Identity, ObjectParams, Sphere, QueryParams);

		for (const FOverlapResult& Hit : Hits)
		{
			verse::entity* HitEntity = verse::ResolveOverlapTargetEntity(Hit, QueryConvertor);
			if (HitEntity == nullptr)
			{
				continue;
			}

			bool bAlreadySeen = false;
			SeenEntities.Add(HitEntity, &bAlreadySeen);
			if (!bAlreadySeen)
			{
				MatchingEntities.Add(HitEntity);
			}
		}
	}

	QueryInstance.AddItemData<UEnvQueryItemType_Entity>(MatchingEntities);
}

FText UEnvQueryGenerator_EntitiesInRadius::GetDescriptionTitle() const
{
	FFormatNamedArguments Args;
	Args.Add(TEXT("DescriptionTitle"), Super::GetDescriptionTitle());
	Args.Add(TEXT("DescribeContext"), UEnvQueryTypes::DescribeContext(SearchCenter));
	return FText::Format(LOCTEXT("DescriptionGenerateEntitiesInRadius", "{DescriptionTitle}: generate set of entities around {DescribeContext}"), Args);
}

FText UEnvQueryGenerator_EntitiesInRadius::GetDescriptionDetails() const
{
	FFormatNamedArguments Args;
	Args.Add(TEXT("Radius"), FText::FromString(SearchRadius.ToString()));
	return FText::Format(LOCTEXT("EntitiesInRadiusDescription", "radius: {Radius}"), Args);
}

#undef LOCTEXT_NAMESPACE
