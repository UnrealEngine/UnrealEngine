// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataProviders/AIDataProvider.h"
#include "EnvironmentQuery/EnvQueryContext.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectMacros.h"

#include "EnvQueryGenerator_EntitiesWithComponent.generated.h"

/**
 * Generates the entities of the querier's simulation that have a component of ComponentClass. An actor querier
 * searches its most relevant simulation entity (its playspace sub-simulation, else the root simulation entity of
 * its world).
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Entities With Component"))
class UEnvQueryGenerator_EntitiesWithComponent : public UEnvQueryGenerator
{
	GENERATED_BODY()

public:
	ENTITYEQS_API UEnvQueryGenerator_EntitiesWithComponent(const FObjectInitializer& ObjectInitializer);

	/**
	 * Component class the entities must have. A class that is not a component generates no item. With or without
	 * the radius filter, an entity without a transform (not in the scene or no transform_component) is skipped.
	 */
	UPROPERTY(EditDefaultsOnly, Category = Generator, meta = (AllowedClasses = "/EntityFramework/_Verse/VNI/Entity.component", AllowAbstract))
	TSubclassOf<UObject> ComponentClass;

	/** If true, only entities within SearchRadius of a SearchCenter location are generated. "Within" requires Distance < Radius. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	FAIDataProviderBoolValue GenerateOnlyEntitiesInRadius;

	/** Max distance between an entity and a SearchCenter location. Zero and negative values generate no item when the radius is used. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	FAIDataProviderFloatValue SearchRadius;

	/** Context that gives the centers of the radius filter. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	TSubclassOf<UEnvQueryContext> SearchCenter;

	ENTITYEQS_API virtual void GenerateItems(FEnvQueryInstance& QueryInstance) const override;

	ENTITYEQS_API virtual FText GetDescriptionTitle() const override;
	ENTITYEQS_API virtual FText GetDescriptionDetails() const override;
};
