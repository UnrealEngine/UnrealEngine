// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Color.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "VectorTypes.h"

class UInteractiveToolManager;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;

namespace UE
{
namespace Geometry
{

/**
 * FBrushRingOverlayIndicator manages a surface-conforming brush ring indicator: a distance-field ring
 * material (see ToolSetupUtil::GetDefaultBrushRingOverlayMaterial) installed as the Overlay Material of
 * the mesh component being brushed, drawing the brush radius and falloff rings where the brush region
 * boundary (sphere or cylinder) intersects the rendered surface, instead of as flat circles in the
 * brush plane.
 *
 * Owning tools call SetActive/SetInactive to install/uninstall the overlay, UpdateBrush each frame to
 * push the brush region description to the material, and Shutdown when the tool shuts down.
 */
class FBrushRingOverlayIndicator
{
public:
	FBrushRingOverlayIndicator() = default;
	FBrushRingOverlayIndicator(const FBrushRingOverlayIndicator&) = delete;
	FBrushRingOverlayIndicator& operator=(const FBrushRingOverlayIndicator&) = delete;
	MODELINGCOMPONENTS_API ~FBrushRingOverlayIndicator();

	/**
	 * Install the ring overlay material on the given Component
	 * @param RingPixelWidth approximate screen-space ring width in pixels, applied on MID creation
	 * @return false if the ring material asset is unavailable (caller should fall back to a flat
	 *  indicator; the failed load is only attempted once per indicator lifetime)
	 */
	MODELINGCOMPONENTS_API bool SetActive(UMeshComponent* Component, UInteractiveToolManager* ToolManager, float RingPixelWidth = 2.5f);

	/** Uninstall the overlay material if currently installed, restoring the component's previous overlay material (if any). Keeps the MID for later reuse. */
	MODELINGCOMPONENTS_API void SetInactive();

	/** @return true if the overlay material is currently installed on a component */
	MODELINGCOMPONENTS_API bool IsActive() const;

	/**
	 * Push the brush region description to the ring material.
	 * @param CapDistanceWorld for a cylinder region, distance back along AxisWorld from CenterWorld to a
	 *  cap plane that clips the region (e.g. a CylinderOnSphere brush region starts at the sphere center);
	 *  negative = uncapped (infinite cylinder)
	 */
	MODELINGCOMPONENTS_API void UpdateBrush(const FVector3d& CenterWorld, const FVector3d& AxisWorld,
		double RadiusWorld, double FalloffFraction, bool bCylinderRegion, double CapDistanceWorld = -1.0);

	/** Set the ring color (alpha forced opaque) */
	MODELINGCOMPONENTS_API void SetLineColor(const FLinearColor& Color);

	/** Uninstall the overlay material and release the MID. 
	 *  Owning tools must call this from their own Shutdown! */
	MODELINGCOMPONENTS_API void Shutdown();

private:
	TStrongObjectPtr<UMaterialInstanceDynamic> RingOverlayMID;
	// latches a failed material load so per-frame SetActive callers do not retry (and re-log) every tick
	bool bMaterialLoadFailed = false;
	TWeakObjectPtr<UMeshComponent> ActiveComponent;
	// overlay material that was installed on ActiveComponent before ours; restored by SetInactive
	TWeakObjectPtr<UMaterialInterface> PreviousOverlayMaterial;
};

} // end namespace Geometry
} // end namespace UE
