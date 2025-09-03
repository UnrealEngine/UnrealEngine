// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVGravity.generated.h"

namespace PV::Facades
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
struct FPVGravitySettings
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

struct FPVGravity
{
	static void ApplyGravity(const FPVGravitySettings& InGravitySettings, FManagedArrayCollection& OutCollection);
	
private :

	static void GeneratePhototropicData(const FPVGravitySettings& InGravitySettings, const PV::Facades::FBranchFacade& InBranchFacade, const PV::Facades::FPointFacade& InPointFacade, TArray<FVector3f>& OutPhototropicDirections);

	static void ApplyGravity(const int32 BranchIndex, const FPVGravitySettings& GravitySettings, const TArray<FVector3f>& PhototropicDirections, FManagedArrayCollection& OutCollection,
		FQuat4f TotalDownForce = FQuat4f::Identity, FVector3f PreviousPosition = FVector3f::ZeroVector, FVector3f PivotPosition = FVector3f::ZeroVector);
};
