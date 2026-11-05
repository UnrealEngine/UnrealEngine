// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	LocalLightSceneProxy.h: Local light scene info definition.
=============================================================================*/

#pragma once

#include "LightSceneProxy.h"

class ULocalLightComponent;
struct FLocalLightSceneProxyDesc;

/** The parts of the point light scene info that aren't dependent on the light policy type. */
class FLocalLightSceneProxy : public FLightSceneProxy
{
public:

	/** The light radius. */
	float Radius;

	/** One over the light's radius. */
	float InvRadius;

	/** Clip box in light local space, as a fraction of the radius. -1 to 1 keeps the whole volume. */
	FVector3f ClipMin;
	FVector3f ClipMax;

	/** Initialization constructors. */
	FLocalLightSceneProxy(const ULocalLightComponent* Component);
	ENGINE_API FLocalLightSceneProxy(const FLocalLightSceneProxyDesc& LightDesc);

	//~Begin FLightSceneProxy Interface
	ENGINE_API virtual float GetMaxDrawDistance() const final override;
	ENGINE_API virtual float GetFadeRange() const final override;
	ENGINE_API virtual float GetShadowMaxDrawDistance() const final override;
	ENGINE_API virtual float GetRadius() const override;
	ENGINE_API virtual bool AffectsBounds(const FBoxSphereBounds& Bounds) const override;
	ENGINE_API virtual bool GetScissorRect(FIntRect& ScissorRect, const FSceneView& View, const FIntRect& ViewRect) const override;
	ENGINE_API virtual bool SetScissorRect(FRHICommandList& RHICmdList, const FSceneView& View, const FIntRect& ViewRect, FIntRect* OutScissorRect = nullptr) const override;
	ENGINE_API virtual FSphere GetBoundingSphere() const override;
	ENGINE_API virtual float GetEffectiveScreenRadius(const FViewMatrices& ShadowViewMatrices, const FIntPoint& CameraViewRectSize) const override;
	ENGINE_API virtual bool GetPerObjectProjectedShadowInitializer(const FBoxSphereBounds& SubjectBounds, class FPerObjectProjectedShadowInitializer& OutInitializer) const override;
	ENGINE_API virtual bool IsLocalLight() const override;
	ENGINE_API void GetClipParameters(FVector3f& OutClipAmountMax, FVector3f& OutClipAmountMin, FVector3f& OutRotationQuatXYZ) const;
	//~End FLightSceneProxy Interface

	/**
	 * Called on the light scene info after it has been passed to the rendering thread to update the rendering thread's cached info when
	 * the light's radius changes.
	 */
	UE_DEPRECATED(5.9, "Use ULightComponent::UpdateProxy(...) so the change is registered with FSceneLightInfoUpdates and FGPUScene's cached LightDataArray stays in sync.")
	void UpdateRadius_GameThread(float Radius);

	/** Updates the light scene info's radius from the component. */
	ENGINE_API void UpdateRadius(float ComponentRadius);

	/** Updates the clip box from the component. Clamps to [-1, 1] and keeps Min at or below Max. */
	ENGINE_API void UpdateClipRanges(const FVector3f& ComponentClipMin, const FVector3f& ComponentClipMax);

	virtual FVector GetPerObjectProjectedShadowProjectionPoint(const FBoxSphereBounds& SubjectBounds) const;

protected:

	float MaxDrawDistance;
	float FadeRange;
	float ShadowMaxDrawDistance;
	float InverseExposureBlend;
};