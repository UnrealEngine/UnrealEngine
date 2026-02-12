// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PVRotateAxillaryBranches.generated.h"

USTRUCT()
struct FPVRotateAxillaryBranchesParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Settings", meta = (Units = Degrees, ClampMin = -180.0f, ClampMax = 180.0f, UIMin = -180.0f, UIMax = 180.0f))
	float Rotation = 0;

	// The generation to start applying the rotation
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = 1, UIMin = 1, UIMax = 20))
	int32 StartGeneration = 1;

	// The number of generations to apply the rotation for (0 = no limit)
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = 0, UIMin = 0, UIMax = 20))
	int32 NumGenerations = 0;

	// The generation of the branch on its parent.
	// A branch with 3 child-branches will have generations 1, 2, 3. Branches starting on the same point have the same generation.
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = 1, UIMin = 1, UIMax = 20))
	int32 StartLocalBranchGeneration = 1;

	// The number of local branch generations to apply the rotation for (0 = no limit)
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = 0, UIMin = 0, UIMax = 20))
	int32 NumLocalBranchGenerations = 0;

	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bAlternatingRotations = true;
};

struct FPVRotateAxillaryBranches
{
	static void ApplyRotateAxillaryBranches(const FPVRotateAxillaryBranchesParams& InRotateAxillaryBranchesParams, FManagedArrayCollection& OutCollection);
};
