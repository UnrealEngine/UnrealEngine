// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ShallowWaterCommon.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogShallowWater, Log, All);

class UPhysicsAsset;

USTRUCT(BlueprintType)
struct FShallowWaterSimParameters 
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Shallow Water")
	float WorldGridSize = 2000.f;
	UPROPERTY(EditAnywhere, Category = "Shallow Water")
	int32 ResolutionMaxAxis = 512;	
};

USTRUCT(BlueprintType)
struct FShallowWaterPhysicsAssetOverride
{
	GENERATED_BODY();

	UPROPERTY(EditAnywhere, Category = "Shallow Water")
	TSoftObjectPtr<UPhysicsAsset> PhysicsAsset;
};

#if WITH_EDITOR
namespace UE::WaterAdvanced::Private
{
	/**
	 * Activates SubsystemBaseClass and any derived classes whose owning module has started, so worlds created while
	 * FApp::CanEverRender() was false receive rendering-gated subsystems once rendering becomes available.
	 */
	void ActivateSubsystemsWhenModuleStarted(UClass* SubsystemBaseClass);
}
#endif // WITH_EDITOR
