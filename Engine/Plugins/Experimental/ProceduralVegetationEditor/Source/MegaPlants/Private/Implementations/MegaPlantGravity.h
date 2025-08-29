// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "MegaPlantGravity.generated.h"

namespace MegaPlants::Facades
{
	class FPointFacade;
	class FBranchFacade;
}

UENUM()
enum class EGravityMode : uint8
{
	Gravity,
	Phototropic
};

USTRUCT()
struct FMegaPlantGravitySettings
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category="Gravity")
	EGravityMode Mode = EGravityMode::Gravity;

	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float Gravity = 0;

	UPROPERTY(EditAnywhere, Category="Gravity", meta=(EditCondition = "Mode == EGravityMode::Gravity"))
	FVector3f Direction = FVector3f::DownVector;

	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f))
	float AngleCorrection = 0;

	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ClampMin=0.0f, ClampMax=1.0f, UIMin=0.0f, UIMax=1.0f, EditCondition = "Mode == EGravityMode::Phototropic"))
	float PhototropicBias = 0;
};

struct FMegaPlantGravity
{
	static void ApplyGravity(const FMegaPlantGravitySettings& InGravitySettings, FManagedArrayCollection& OutCollection);
	
private :

	static void GeneratePhototropicData(const FMegaPlantGravitySettings& InGravitySettings, const MegaPlants::Facades::FBranchFacade& InBranchFacade, const MegaPlants::Facades::FPointFacade& InPointFacade, TArray<FVector3f>& OutPhototropicDirections);

	static void ApplyGravity(const int32 BranchIndex, const FMegaPlantGravitySettings& GravitySettings, const TArray<FVector3f>& PhototropicDirections, FManagedArrayCollection& OutCollection,
		FQuat4f TotalDownForce = FQuat4f::Identity, FVector3f PreviousPosition = FVector3f::ZeroVector, FVector3f PivotPosition = FVector3f::ZeroVector);
};
