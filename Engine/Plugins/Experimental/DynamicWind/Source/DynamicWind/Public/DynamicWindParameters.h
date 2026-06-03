// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DynamicWindParameters.generated.h"

class UTexture;

USTRUCT(BlueprintType)
struct FDynamicWindParameters
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	FVector SimulationCenter = FVector::Zero();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	float SimulationExtents = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	FVector WindDirection = FVector::ForwardVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	float WindSpeed = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	float WindAmplitude = 1.0f;

	/** Lower bound of the flutter frequency band, in Hz. Bottom of the log-spaced
	 *  phase-bank range and the per-bone shedding-frequency clamp floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind", meta = (ClampMin = "0.01"))
	float MinFlutterFrequency = 0.5f;

	/** Upper bound of the flutter frequency band, in Hz. Ceiling of the phase-bank
	 *  range and per-bone shedding clamp. Above ~half the sim rate, flutter aliases/buzzes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind", meta = (ClampMin = "0.01"))
	float MaxFlutterFrequency = 12.0f;

	/** Wind speed (m/s) where the flutter wind-ramp begins (below this, flutter uses the Start scales). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterWindRampStart = 0.0f;

	/** Wind speed (m/s) where the flutter wind-ramp reaches its End scales. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterWindRampEnd = 20.0f;

	/** Flutter frequency multiplier (x natural x per-group FlutterFrequency) at/below WindRampStart. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterFrequencyScaleStart = 0.5f;

	/** Flutter frequency multiplier at/above WindRampEnd. >1 speeds flutter up in strong wind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterFrequencyScaleEnd = 1.0f;

	/** Flutter amplitude (intensity) multiplier at/below WindRampStart. The main flutter intensity knob. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterAmplitudeScaleStart = 1.0f;

	/** Flutter amplitude multiplier at/above WindRampEnd. Set > Start to intensify flutter in strong wind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterAmplitudeScaleEnd = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	TObjectPtr<UTexture> WindTexture = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	FVector4f DebugModulation = FVector4f::Zero();
};

USTRUCT(BlueprintType)
struct FDynamicWindForceParameters
{
	GENERATED_BODY()

	/** World-space origin of the force in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force")
	FVector Origin = FVector::ZeroVector;

	/** Pressure at the force origin in pascals (Pa). Multiplied by per-bone DragArea (m^2)
	 *  during evaluation to produce force in N. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force", meta = (ClampMin = "0.0"))
	float Strength = 1.0f;

	/** Spherical radius of the force volume in centimeters. Bones farther than Radius from
	 *  Origin receive no force. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force", meta = (ClampMin = "0.0"))
	float Radius = 500.0f;

	/** Exponent applied to the radial falloff. 1.0 = linear from full at center to zero at
	 *  Radius; 2.0 = quadratic (default, smooth interior with sharp edge); higher concentrates
	 *  effect near the center. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Force", meta = (ClampMin = "0.0"))
	float FalloffPower = 2.0f;
};

USTRUCT(BlueprintType)
struct FDynamicWindForceHandle
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Index = INDEX_NONE;

	UPROPERTY()
	uint32 Generation = 0;

	bool IsValid() const
	{
		return Index != INDEX_NONE;
	}

	bool operator==(const FDynamicWindForceHandle& Other) const
	{
		return Index == Other.Index && Generation == Other.Generation;
	}

	bool operator!=(const FDynamicWindForceHandle& Other) const
	{
		return !(*this == Other);
	}

	friend uint32 GetTypeHash(const FDynamicWindForceHandle& H)
	{
		return HashCombine(GetTypeHash(H.Index), GetTypeHash(H.Generation));
	}
};

USTRUCT(BlueprintType)
struct FDynamicWindPushCapsuleParameters
{
	GENERATED_BODY()

	/** World-space endpoint A of the capsule's central axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|PushCapsule")
	FVector A = FVector::ZeroVector;

	/** World-space endpoint B of the capsule's central axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|PushCapsule")
	FVector B = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|PushCapsule", meta = (ClampMin = "0.0"))
	float Radius = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|PushCapsule", meta = (ClampMin = "0.0"))
	float Strength = 1000.0f;

	/** Power on penetration depth: 1=linear, 2=quadratic. Higher concentrates push near the surface. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|PushCapsule", meta = (ClampMin = "0.0"))
	float PenetrationFalloff = 1.0f;
};

USTRUCT(BlueprintType)
struct FDynamicWindPushCapsuleHandle
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Index = INDEX_NONE;

	UPROPERTY()
	uint32 Generation = 0;

	bool IsValid() const
	{
		return Index != INDEX_NONE;
	}

	bool operator==(const FDynamicWindPushCapsuleHandle& Other) const
	{
		return Index == Other.Index && Generation == Other.Generation;
	}

	bool operator!=(const FDynamicWindPushCapsuleHandle& Other) const
	{
		return !(*this == Other);
	}

	friend uint32 GetTypeHash(const FDynamicWindPushCapsuleHandle& H)
	{
		return HashCombine(GetTypeHash(H.Index), GetTypeHash(H.Generation));
	}
};
