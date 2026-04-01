// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Utils/PVFloatRamp.h"
#include "PVRotateBranches.generated.h"

UENUM()
enum class EPVGradientBlendMode : uint8
{
	Multiply,
	Add,
	Min,
	Max,
	Lerp
};

USTRUCT()
struct FPVRotateBranchesParams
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

	// Scales the rotation amount based on the branch's position along the whole plant.
	// The X axis is the plant gradient (0 = root, 1 = tip) and the Y axis is the rotation multiplier.
	UPROPERTY(EditAnywhere, Category="Settings", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=-1.0f, YAxisMax=1.0f))
	FPVFloatRamp PlantGradientMultiplier;

	// Scales the rotation amount based on the branch's position along its parent branch.
	// The X axis is the branch gradient (0 = branch root, 1 = branch tip) and the Y axis is the rotation multiplier.
	UPROPERTY(EditAnywhere, Category="Settings", meta=(XAxisMin=0.0f, XAxisMax=1.0f, YAxisMin=-1.0f, YAxisMax=1.0f))
	FPVFloatRamp BranchGradientMultiplier;

	// How PlantGradientMultiplier and BranchGradientMultiplier are combined.
	UPROPERTY(EditAnywhere, Category="Settings")
	EPVGradientBlendMode GradientBlendMode = EPVGradientBlendMode::Lerp;

	// 0=use only plant gradient, 1=use only branch gradient
	UPROPERTY(EditAnywhere, Category="Settings", meta=(ClampMin=0, ClampMax=1, UIMin=0, UIMax=1, EditCondition="GradientBlendMode==EPVGradientBlendMode::Lerp", EditConditionHides))
	float BranchGradientBias = 0.f;

	// When enabled, successive axillary branches alternate the rotation direction (e.g. +angle, -angle, +angle, ...).
	UPROPERTY(EditAnywhere, Category = "Settings")
	bool bAlternatingRotations = true;

	// How much random variation is applied to the rotation angle (0 = no randomness, 1 = full random offset).
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = 0, ClampMax = 1, UIMin = 0, UIMax = 1))
	float Randomness = 0.f;

	// Seed used to generate the random rotation offsets. Change this to get a different random variation.
	UPROPERTY(EditAnywhere, Category = "Settings")
	int32 RandomSeed = 0;

	FPVRotateBranchesParams()
	{
		InitializeLinearCurve(PlantGradientMultiplier);
		InitializeLinearCurve(BranchGradientMultiplier);
	}

private:
	static void InitializeLinearCurve(FPVFloatRamp& Curve)
	{
		Curve.EditorCurveData.Reset();
		const FKeyHandle Handle0 = Curve.EditorCurveData.AddKey(0.0f, 0.0f);
		const FKeyHandle Handle1 = Curve.EditorCurveData.AddKey(1.0f, 1.0f);

		Curve.EditorCurveData.SetKeyInterpMode(Handle0, RCIM_Linear);
		Curve.EditorCurveData.SetKeyInterpMode(Handle1, RCIM_Linear);
	}
};

struct FPVRotateBranches
{
	static void ApplyRotateBranches(const FPVRotateBranchesParams& InRotateBranchesParams, FManagedArrayCollection& OutCollection);
};
