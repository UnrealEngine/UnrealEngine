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
	 * A light property changed that only applies when the render state is created, so it is destroyed and rebuilt.
	 * The light equivalent of ULightComponent::MarkRenderStateDirty; RenderStateDirty above is the primitive sweep.
	 */
	const FName LightRenderStateInvalidated = FName(TEXT("LightRenderStateInvalidated"));

	/**
	 * A light property changed that updates the render state in place: color, intensity, temperature, indirect lighting scale, volumetric scattering.
	 * The light equivalent of the dynamic data changes ULightComponent applies through UpdateColorAndBrightness.
	 * The consumer still rebuilds when the change flips whether the light renders at all or touches the specular or diffuse scale.
	 */
	const FName LightDynamicPropertyChanged = FName(TEXT("LightDynamicPropertyChanged"));

	const FName RenderStateDirty = FName(TEXT("RenderStateDirty"));
	
#if WITH_EDITOR
	const FName SelectionChanged = FName(TEXT("SelectionChanged"));
	const FName LevelEditingStateChanged = FName(TEXT("LevelEditingStateChanged"));

	/**
	 * The editor sprite's visualization state changed in a way that only applies when the render state is created (hidden in editor).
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

/**
 * The two stages of the Mass end-of-frame pass, declared by the render-state processors through UMassProcessor::ProcessingPhaseName.
 * UMassEndOfFrameSubsystem runs them from the world's end-of-frame point, so presentation is current for every drawn frame.
 * Two stages because the Setup stage defers the derived render-state fragments through the command buffer, which is flushed at the end of each stage.
 * The create and update passes consume them in the Apply stage.
 * The names are stages, not processing phases.
 * A stage is skipped unless one of its processors has work (UMassProcessor::HasPendingWork), and runs whole when one has.
 */
namespace UE::MassEngine::EndOfFrameStageNames
{
	/** Render-state setup and ISM instantiation: the passes that add the derived render-state fragments. */
	const FName Setup = FName(TEXT("MassEndOfFrameSetup"));

	/** Render-state creation, signal-driven updates, transform application and ISM instance updates: the passes that reach the scene. */
	const FName Apply = FName(TEXT("MassEndOfFrameApply"));
}
