// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MassCharacterTypes.h"
#include "MassCharacterVisualizationHandler.h"
#include "UObject/ObjectPtr.h"

#include "MassCharacterKeyedTestVisualizationHandler.generated.h"

/** Supplies Key for every actor and resolves it with the default handler behavior, as an authored ISKM handler does. */
UCLASS()
class UMassCharacterKeyedTestVisualizationHandler : public UMassCharacterVisualizationHandler
{
	GENERATED_BODY()

public:
	virtual FMassCharacterVisualizationKey GetVisualizationDataForActor(AActor* TargetActor) const override
	{
		return FMassCharacterVisualizationKey(Key);
	}

	UPROPERTY(Transient)
	TObjectPtr<const UObject> Key;
};
