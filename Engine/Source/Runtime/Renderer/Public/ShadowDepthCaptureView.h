// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 *	Captured view for the CSM shadow-depth freeze flow. Gameplay-side code constructs one of these
 *	on the game thread and publishes it as a component of the light's state stream entity; the renderer
 *	stores it on FShadowSceneExtension keyed by SceneData::FLightId, and the directional-cascade math threads
 *	it through as an optional override when fitting cascades / setting up scissor / gating the freeze.
 *
 *	POD. Lives in the Renderer module so this feature's implementation detail does not leak into the
 *	public Engine surface; gameplay producers see it only through Renderer's public include path.
 */
struct FShadowDepthCaptureView
{
	FMatrix WorldToView;
	FMatrix ViewToClip;
	FVector ViewOrigin;
	float   NearClippingDistance = 0.f;

	/** New for each capture request: the renderer applies a request once, so a frozen capture stays frozen until the next one. */
	uint32  RequestId = 0;

	/** A cleared view, published as one without a near plane. */
	bool IsValid() const { return NearClippingDistance > 0.f; }
};
