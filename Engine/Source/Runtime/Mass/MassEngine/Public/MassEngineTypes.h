// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogCategory.h"
#include "UObject/NameTypes.h"

MASSENGINE_API DECLARE_LOG_CATEGORY_EXTERN(LogMassEngine, Warning, All);

namespace UE::Mass::Signals
{
	const FName TransformChanged = FName(TEXT("TransformChanged"));
	/**
	 * The render-only pose (FMassRenderTransformOverrideFragment) changed while the simulated transform did not.
	 * Only render states consume it, so navigation and audio never re-read an unchanged simulated pose.
	 */
	const FName RenderTransformChanged = FName(TEXT("RenderTransformChanged"));
	const FName MeshChanged = FName(TEXT("MeshChanged"));
	const FName MeshVisualPropertyChanged = FName(TEXT("MeshVisualPropertyChanged"));
	const FName CollisionSettingsChanged = FName(TEXT("CollisionSettingsChanged"));
	/**
	 * A light property changed that its scene proxy only takes at construction, so the proxy is destroyed and rebuilt.
	 * The light equivalent of ULightComponent::MarkRenderStateDirty; RenderStateDirty above is the primitive sweep.
	 */
	const FName LightRenderStateInvalidated = FName(TEXT("LightRenderStateInvalidated"));
	/**
	 * A light property changed that the live proxy accepts in place: color, intensity, temperature, indirect lighting scale, volumetric scattering.
	 * The light equivalent of the dynamic data changes ULightComponent applies through UpdateColorAndBrightness.
	 * The consumer still rebuilds when the change flips whether the light renders at all or touches the specular or diffuse scale.
	 */
	const FName LightDynamicPropertyChanged = FName(TEXT("LightDynamicPropertyChanged"));
	const FName RenderStateDirty = FName(TEXT("RenderStateDirty"));
	
#if WITH_EDITOR
	const FName SelectionChanged = FName(TEXT("SelectionChanged"));
	const FName LevelEditingStateChanged = FName(TEXT("LevelEditingStateChanged"));
	/**
	 * The editor sprite's visualization state changed in a way its proxy only takes at construction (hidden in editor).
	 * Only the sprite kind handles it, so a sprite rebuild never reaches a mesh on the same entity the way RenderStateDirty does.
	 */
	const FName EditorSpriteVisualizationChanged = FName(TEXT("EditorSpriteVisualizationChanged"));
#endif // WITH_EDITOR
}

namespace UE::Mass::ProcessorGroupNames
{
	const FName SetupRenderState = FName(TEXT("SetupRenderState"));
	const FName UpdateRenderState = FName(TEXT("UpdateRenderState"));
	const FName CreateRenderState = FName(TEXT("CreateRenderState"));

	const FName SetupBatchedInitializations = FName(TEXT("SetupBatchedInitializations"));
	const FName ProcessBatchedInitializations = FName(TEXT("ProcessBatchedInitializations"));
}