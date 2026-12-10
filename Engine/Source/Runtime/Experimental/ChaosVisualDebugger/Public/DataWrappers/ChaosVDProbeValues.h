// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Templates/Requires.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include <type_traits>

#include "ChaosVDProbeValues.generated.h"

/**
 * Named values to trace as particle extra data while iterating with Live Coding.
 *
 * This struct exists to speed up Live Coding iteration. Live Coding cannot link a new USTRUCT
 * declared in one module and used from another in the same patch, and a new USTRUCT in a widely
 * included header recompiles every file that includes it. Filling this bag instead keeps each new
 * probe a .cpp-only change.
 *
 * Prefer a dedicated USTRUCT for data that stays traced: it reads better in the CVD details panel.
 *
 * Usage:
 *   FChaosVDProbeValues Probe;
 *   Probe.Add(TEXT("RelVVel"), RelativeVerticalVelocity);   // Scalars
 *   Probe.Add(TEXT("bWithinReach"), bIsFloorWithinReach);   // Bools
 *   Probe.Add(TEXT("ServerFrame"), ServerFrame);            // Ints
 *   Probe.Add(TEXT("ImpactNormal"), Hit.ImpactNormal);      // Vectors
 *   Probe.Add(TEXT("Facing"), Transform.GetRotation());     // Quats
 *   Probe.Add(TEXT("Mode"), MovementModeName);              // Names
 *   CVD_TRACE_PARTICLE_EXTRA_DATA(SolverID, ParticleID, "LandingProbe", FChaosVDProbeValues, Probe);
 */
USTRUCT(MinimalAPI)
struct FChaosVDProbeValues
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, double> Scalars;

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, int64> Ints;

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, bool> Bools;

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, FVector> Vectors;

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, FQuat> Quats;

	UPROPERTY(VisibleAnywhere, Category="Probe")
	TMap<FName, FName> Names;

	/** The Add overloads are inline so that a new probe call site adds no exported symbols. */
	template <typename T UE_REQUIRES(std::is_arithmetic_v<T>)>
	void Add(FName Key, T Value)
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			Bools.Add(Key, Value);
		}
		else if constexpr (std::is_integral_v<T>)
		{
			Ints.Add(Key, static_cast<int64>(Value));
		}
		else
		{
			Scalars.Add(Key, static_cast<double>(Value));
		}
	}

	void Add(FName Key, const FVector& Value)
	{
		Vectors.Add(Key, Value);
	}

	void Add(FName Key, const FQuat& Value)
	{
		Quats.Add(Key, Value);
	}

	void Add(FName Key, FName Value)
	{
		Names.Add(Key, Value);
	}
};
