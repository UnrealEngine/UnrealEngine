// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Generators/EnvQueryGenerator_EntitiesWithComponent.h"

#include "Component.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "Entity.h"
#include "EntityEQSGeneratorUtils.h"
#include "EntityRegistry.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "EnvironmentQuery/EnvQueryTypes.h"
#include "Items/EnvQueryItemType_Entity.h"
#include "SimulationEntity.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnvQueryGenerator_EntitiesWithComponent)

#define LOCTEXT_NAMESPACE "EnvQueryGenerator"

UEnvQueryGenerator_EntitiesWithComponent::UEnvQueryGenerator_EntitiesWithComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ItemType = UEnvQueryItemType_Entity::StaticClass();

	GenerateOnlyEntitiesInRadius.DefaultValue = true;
	SearchRadius.DefaultValue = 500.0f;
	SearchCenter = UEnvQueryContext_Querier::StaticClass();
}

void UEnvQueryGenerator_EntitiesWithComponent::GenerateItems(FEnvQueryInstance& QueryInstance) const
{
	// Null for a class that is not a component: castable_subtype asserts on an invalid type.
	const TSubclassOf<verse::component> ComponentType = ComponentClass.Get();
	if (ComponentType.Get() == nullptr)
	{
		return;
	}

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

	verse::simulation_entity* Simulation = UE::EntityEQS::Private::FindQuerySimulationEntity(*QueryOwner, *World);
	if (Simulation == nullptr)
	{
		return;
	}

	const TArray<TNonNullPtr<verse::entity>> FoundEntities = EntityRegistry::FindDescendantEntitiesWithComponent(Simulation, ComponentType.Get());

	// The registry descends into nested simulations, whose entities (and the nested simulation entities) are not items.
	const auto IsInSimulation = [Simulation](verse::entity* Entity)
	{
		return ASimulationEntity::GetSimulationEntity(Entity) == Simulation;
	};

	GenerateOnlyEntitiesInRadius.BindData(QueryOwner, QueryInstance.QueryID);
	const bool bUseRadius = GenerateOnlyEntitiesInRadius.GetValue();

	TArray<verse::entity*> MatchingEntities;
	if (bUseRadius)
	{
		TArray<FVector> ContextLocations;
		QueryInstance.PrepareContext(SearchCenter, ContextLocations);

		SearchRadius.BindData(QueryOwner, QueryInstance.QueryID);
		const float RadiusValue = SearchRadius.GetValue();
		if (RadiusValue <= 0.0f)
		{
			return;
		}

		const float RadiusSq = FMath::Square(RadiusValue);

		for (const TNonNullPtr<verse::entity>& Entity : FoundEntities)
		{
			FTransform Transform;
			if (!IsInSimulation(Entity) || !UEnvQueryItemType_Entity::GetEntityTransform(Entity, Transform))
			{
				continue;
			}

			const FVector EntityLocation = Transform.GetLocation();
			for (const FVector& ContextLocation : ContextLocations)
			{
				if (FVector::DistSquared(ContextLocation, EntityLocation) < RadiusSq)
				{
					MatchingEntities.Add(Entity);
					break;
				}
			}
		}
	}
	else
	{
		// An item without a location would be scored at FAISystem::InvalidLocation and distort normalization.
		MatchingEntities.Reserve(FoundEntities.Num());
		for (const TNonNullPtr<verse::entity>& Entity : FoundEntities)
		{
			FTransform Transform;
			if (IsInSimulation(Entity) && UEnvQueryItemType_Entity::GetEntityTransform(Entity, Transform))
			{
				MatchingEntities.Add(Entity);
			}
		}
	}

	QueryInstance.AddItemData<UEnvQueryItemType_Entity>(MatchingEntities);
}

FText UEnvQueryGenerator_EntitiesWithComponent::GetDescriptionTitle() const
{
	FFormatNamedArguments Args;
	Args.Add(TEXT("DescriptionTitle"), Super::GetDescriptionTitle());
	Args.Add(TEXT("ComponentClass"), FText::FromString(GetNameSafe(ComponentClass)));

	if (!GenerateOnlyEntitiesInRadius.IsDynamic() && !GenerateOnlyEntitiesInRadius.GetValue())
	{
		return FText::Format(LOCTEXT("DescriptionGenerateEntitiesWithComponent", "{DescriptionTitle}: generate set of entities with {ComponentClass}"), Args);
	}

	Args.Add(TEXT("DescribeContext"), UEnvQueryTypes::DescribeContext(SearchCenter));
	return FText::Format(LOCTEXT("DescriptionGenerateEntitiesWithComponentAroundContext", "{DescriptionTitle}: generate set of entities with {ComponentClass} around {DescribeContext}"), Args);
}

FText UEnvQueryGenerator_EntitiesWithComponent::GetDescriptionDetails() const
{
	if (!GenerateOnlyEntitiesInRadius.IsDynamic() && !GenerateOnlyEntitiesInRadius.GetValue())
	{
		return FText::GetEmpty();
	}

	FFormatNamedArguments Args;
	Args.Add(TEXT("Radius"), FText::FromString(SearchRadius.ToString()));
	return FText::Format(LOCTEXT("EntitiesWithComponentDescription", "radius: {Radius}"), Args);
}

#undef LOCTEXT_NAMESPACE
