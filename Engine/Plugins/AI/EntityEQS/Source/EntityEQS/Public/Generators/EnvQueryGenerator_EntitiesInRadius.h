// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "DataProviders/AIDataProvider.h"
#include "Engine/EngineTypes.h"
#include "EnvironmentQuery/EnvQueryContext.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectMacros.h"

#include "EnvQueryGenerator_EntitiesInRadius.generated.h"

/**
 * Generates the entities whose collision bodies overlap a sphere of SearchRadius around each SearchCenter location.
 * Entities without a collision body are not found. The querier entity is not removed from the result, as with
 * the Actors Of Class generator: add a test to filter it out.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Entities In Radius"))
class UEnvQueryGenerator_EntitiesInRadius : public UEnvQueryGenerator
{
	GENERATED_BODY()

public:
	ENTITYEQS_API UEnvQueryGenerator_EntitiesInRadius(const FObjectInitializer& ObjectInitializer);

	/** Radius of the overlap sphere. Zero and negative values generate no item. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	FAIDataProviderFloatValue SearchRadius;

	/** Context that gives the centers of the overlap spheres. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	TSubclassOf<UEnvQueryContext> SearchCenter;

	/** Object types of the bodies to find. Empty finds bodies of all object types. */
	UPROPERTY(EditDefaultsOnly, Category = Generator)
	TArray<TEnumAsByte<EObjectTypeQuery>> ObjectTypes;

	ENTITYEQS_API virtual void GenerateItems(FEnvQueryInstance& QueryInstance) const override;

	ENTITYEQS_API virtual FText GetDescriptionTitle() const override;
	ENTITYEQS_API virtual FText GetDescriptionDetails() const override;
};
