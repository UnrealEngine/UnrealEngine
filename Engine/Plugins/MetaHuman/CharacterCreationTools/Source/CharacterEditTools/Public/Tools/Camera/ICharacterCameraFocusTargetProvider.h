// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Vector.h"

// CoreUObject
#include "UObject/Interface.h"
#include "UObject/NameTypes.h"

#include "ICharacterCameraFocusTargetProvider.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

/**
 * Blueprint-compatible focus geometry supplied by ICharacterCameraFocusTargetProvider. Mirrors the fields of
 * FBoxSphereBounds, which is not a reflected type and so cannot cross a Blueprint interface boundary. Exposing
 * the geometry as a reflected struct lets Blueprint actors provide per-target framing bounds to the camera tool.
 */
USTRUCT(BlueprintType)
struct FCharacterCameraFocusBounds
{
	GENERATED_BODY()

	/** World-space center of the region to frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FVector Origin = FVector::ZeroVector;

	/** Per-axis half-size of the region to frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	FVector BoxExtent = FVector::ZeroVector;

	/** Radius of the bounding sphere (mirrors FBoxSphereBounds::SphereRadius). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera")
	float SphereRadius = 0.0f;
};

UINTERFACE(MinimalAPI, BlueprintType, meta = (DisplayName = "Character Camera Focus Target Provider"))
class UCharacterCameraFocusTargetProvider : public UInterface
{
	GENERATED_BODY()
};

/**
 * Supplies the world-space geometry the camera tool frames against, per named focus target. A UINTERFACE so a
 * scene object that owns the character's meshes can implement it in C++ (e.g. the preview actor) or, via
 * BlueprintNativeEvent, in a Blueprint actor. The set of supported targets is owned by the implementer: the
 * camera config's frames reference targets by name, and unsupported names are reported by returning false.
 *
 * This decouples the tool's framing POLICY (per-frame distance scale / offset / rotation, authored in the
 * camera config) from the scene GEOMETRY (where the head / body / hands / feet actually are): the camera does
 * not know where the meshes are, and the mesh owner does not move the camera.
 */
class ICharacterCameraFocusTargetProvider
{
	GENERATED_BODY()

public:
	/**
	 * Returns the world-space bounds to frame for the named focus target; false if the provider doesn't support
	 * the target (the tool then falls back to the config's fallback target, or skips framing). Implementable in
	 * C++ (GetCameraFocusBounds_Implementation) or Blueprint.
	 */
	UFUNCTION(BlueprintNativeEvent, Category = "CharacterEdit|Camera")
	UE_API bool GetCameraFocusBounds(FName FocusTarget, FCharacterCameraFocusBounds& OutBounds) const;
};

#undef UE_API