// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DynamicWindParameters.generated.h"

class UTexture;
class UTextureRenderTargetVolume;

USTRUCT(BlueprintType)
struct FDynamicWindParameters
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	FVector WindDirection = FVector::ForwardVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	float WindSpeed = 5.0f;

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
	float FlutterWindRampStart = 3.0f;

	/** Wind speed (m/s) where the flutter wind-ramp reaches its End scales. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.0"))
	float FlutterWindRampEnd = 20.0f;

	/** Flutter frequency multiplier (x natural x per-group FlutterFrequency) at/below WindRampStart. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.01", UIMin = "0.05", UIMax = "4.0"))
	float FlutterFrequencyScaleStart = 0.25f;

	/** Flutter frequency multiplier at/above WindRampEnd. >1 speeds flutter up in strong wind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.01", UIMin = "0.05", UIMax = "4.0"))
	float FlutterFrequencyScaleEnd = 1.0f;

	/** Flutter amplitude (intensity) multiplier at/below WindRampStart. The main flutter intensity knob. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.01", UIMin = "0.05", UIMax = "4.0"))
	float FlutterAmplitudeScaleStart = 1.0f;

	/** Flutter amplitude multiplier at/above WindRampEnd. Set > Start to intensify flutter in strong wind. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|Flutter", meta = (ClampMin = "0.01", UIMin = "0.05", UIMax = "4.0"))
	float FlutterAmplitudeScaleEnd = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	TObjectPtr<UTexture> WindTexture = nullptr;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind")
	FVector4f DebugModulation = FVector4f::Zero();
};

USTRUCT(BlueprintType)
struct FDynamicWindSimulationVolumeParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|SimulationVolume")
	TObjectPtr<UTextureRenderTargetVolume> VolumeTexture = nullptr;

	/** Maps the volume's texture space [0, 1] to world space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|SimulationVolume")
	FTransform VolumeUVToWorld = FTransform::Identity;

	/**
	 * Converts sampled velocity units to meters per second. Use 0.01 for centimeters/second. Zero is not
	 * allowed: it silences the volume while its occupancy is still built and dispatched every frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWind|SimulationVolume", meta = (ClampMin = "0.0001"))
	float VelocityToMeters = 0.01f;
};

USTRUCT(BlueprintType)
struct FDynamicWindSimulationVolumeHandle
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Index = INDEX_NONE;

	UPROPERTY()
	uint32 Generation = 0;

	FDynamicWindSimulationVolumeHandle() = default;
	FDynamicWindSimulationVolumeHandle(int32 InIndex, uint32 InGeneration)
		: Index(InIndex)
		, Generation(InGeneration)
	{
	}

	bool IsValid() const
	{
		return Index != INDEX_NONE;
	}

	bool operator==(const FDynamicWindSimulationVolumeHandle& Other) const
	{
		return Index == Other.Index && Generation == Other.Generation;
	}

	friend uint32 GetTypeHash(const FDynamicWindSimulationVolumeHandle& Handle)
	{
		return HashCombine(GetTypeHash(Handle.Index), GetTypeHash(Handle.Generation));
	}
};

UENUM(BlueprintType)
enum class EDynamicWindForceType : uint8
{
	Steady UMETA(DisplayName = "Steady"),
	Shockwave UMETA(DisplayName = "Shockwave")
};

UENUM(BlueprintType)
enum class EDynamicWindForceBasis : uint8
{
	Radial UMETA(DisplayName = "Radial"),
	Directional UMETA(DisplayName = "Directional"),
	Swirl UMETA(DisplayName = "Swirl"),
	Cone UMETA(DisplayName = "Cone")
};

USTRUCT(BlueprintType)
struct FDynamicWindForceParameters
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce")
	EDynamicWindForceType Type = EDynamicWindForceType::Steady;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce")
	EDynamicWindForceBasis Basis = EDynamicWindForceBasis::Radial;

	/** World-space origin of the force in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce")
	FVector Origin = FVector::ZeroVector;

	/** Pressure at the force origin in pascals (Pa). Multiplied by per-bone DragArea (m^2)
	 *  during evaluation to produce force in N. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0"))
	float Strength = 1.0f;

	/** Spherical radius of the force volume in centimeters. Bones farther than Radius from
	 *  Origin receive no force. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0"))
	float Radius = 500.0f;

	/** Exponent applied to the radial falloff. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0"))
	float FalloffPower = 2.0f;

	/** World time at which the expanding shockwave begins. Negative means a steady force. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce")
	float StartTime = -1.0f;

	/** Shockwave expansion speed in centimeters per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0"))
	float ExpansionSpeed = 0.0f;

	/** Per-component shell duration in seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0", EditCondition = "Type == EDynamicWindForceType::Shockwave", EditConditionHides))
	float ShellDuration = 0.12f;

	/** Multiplier for the negative Friedlander pressure lobe. 1 = physical amplitude. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "4.0", EditCondition = "Type == EDynamicWindForceType::Shockwave", EditConditionHides))
	float SuctionStrength = 1.0f;

	/** Unit direction of the force axis in world space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce")
	FVector LobeDirection = FVector::ForwardVector;

	/** 0 = spherical wave, 1 = strongest directional warp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0", ClampMax = "1.0", EditCondition = "Basis == EDynamicWindForceBasis::Radial", EditConditionHides))
	float LobeAmount = 0.0f;

	/** Extends the volume forward along the force axis. Zero produces a sphere. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "0.0", EditCondition = "Type != EDynamicWindForceType::Shockwave && Basis != EDynamicWindForceBasis::Cone", EditConditionHides))
	float HalfHeight = 0.0f;

	/** Swirl core radius in centimeters. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "1.0", EditCondition = "Basis == EDynamicWindForceBasis::Swirl", EditConditionHides))
	float SwirlCoreRadius = 100.0f;

	/** Cone half-angle in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = (ClampMin = "1.0", ClampMax = "89.0", EditCondition = "Basis == EDynamicWindForceBasis::Cone", EditConditionHides))
	float ConeAngleDegrees = 30.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = ())
	float TurbulenceScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DynamicWindForce", meta = ())
	float TurbulenceRate = 1.0f;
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
