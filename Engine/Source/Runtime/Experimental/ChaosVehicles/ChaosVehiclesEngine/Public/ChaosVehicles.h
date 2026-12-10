// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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



