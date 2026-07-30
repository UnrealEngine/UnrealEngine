// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Physics/Experimental/PhysScene_Chaos.h"

#include "ChaosVehicles.generated.h"

class UChaosVehicles;

/**
* UChaosVehicles (UObject)
*
*/
UCLASS(MinimalAPI, customconstructor)
class UChaosVehicles : public UObject
{
	GENERATED_UCLASS_BODY()

public:
	CHAOSVEHICLESENGINE_API UChaosVehicles(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
	bool IsVisible() { return true; }
};



