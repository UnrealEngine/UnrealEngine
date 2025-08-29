// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MegaPlantRemoveBranches.generated.h"

struct FManagedArrayCollection;

UENUM()
enum class ERemoveBranchesBasis : uint8
{
	Length,
	Radius,
	Light,
	Age,	
	Generation
};

struct FMegaPlantRemoveBranches
{
	static void ApplyRemoveBranches(const ERemoveBranchesBasis InBasis, const float Threshold, FManagedArrayCollection& OutCollection);
};
