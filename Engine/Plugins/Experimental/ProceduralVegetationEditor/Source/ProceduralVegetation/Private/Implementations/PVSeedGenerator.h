// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVSeedGenerator.generated.h"

USTRUCT()
struct  FPVSeedPoint
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Seed")
	FVector Position = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category = "Seed")
	FVector ApicalDirection = FVector::UpVector;

	UPROPERTY(EditAnywhere, Category = "Seed")
	FVector AxillaryDirection = FVector::ForwardVector;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 BranchNumber = 1;

	UPROPERTY(EditAnywhere, Category = "Seed")
	float LengthFromRoot = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 PlantNumber = 1;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedBranchParentNumber = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedBranchSourceBudNumber = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedGeneration = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedMaxBranchNumber = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedMaxBudNumber = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedPlantNumber = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	float SeedPScale = 0.1;

	UPROPERTY(EditAnywhere, Category = "Seed")
	float SeedPScaleRatio = 1.0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	uint32 SeedType = 0;

	UPROPERTY(EditAnywhere, Category = "Seed")
	FVector UpVector = FVector::RightVector;
};

UCLASS()
class UPVSeedGenerator : public UObject
{
	GENERATED_BODY()

public:
	const FPVSeedPoint& GetSeedPoint() const { return SeedPoint; }

private:
	UPROPERTY(EditAnywhere, Category = "Seed")
	FPVSeedPoint SeedPoint;
};
