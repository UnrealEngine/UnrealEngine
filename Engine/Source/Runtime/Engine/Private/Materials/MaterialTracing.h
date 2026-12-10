// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ContainersFwd.h"
#include "Materials/MaterialProxyTracing.h"
#include "RenderTracing.h"

#if UE_RENDER_TRACING_ENABLED

class FMaterial;
class IPrimitiveComponent;
class UMaterialInstance;
class UMaterialInterface;

namespace RenderTracing
{

enum class EMaterialUpdateSource : uint8
{
	ShaderCompile,
	UpdateContext
};

// How the primitives using the updated materials were refreshed.
enum class EMaterialUpdateRefreshMode : uint8
{
	None,
	// Cached mesh draw commands and Nanite shading bins were rebuilt in place by UpdateStaticMeshesForMaterials().
	StaticDrawLists,
	RecreateRenderStates,
	ReregisterComponents
};

// Starts tracing a material update and returns its ID, which correlates the events emitted while the update propagates.
// Options are the FMaterialUpdateContext::EOptions flags, 0 for other sources.
// Only update contexts call MaterialUpdateEnd(). Other sources only mark the affected primitives dirty and the refresh happens later, so
// there's no point at which the update is complete.
// Returns 0 if the MaterialCache channel is disabled, in which case the other update events are skipped.
uint64 BeginMaterialUpdate(EMaterialUpdateSource Source, uint32 Options);

void MaterialUpdateEnd(uint64 UpdateID, EMaterialUpdateRefreshMode RefreshMode, bool bProcessed);

void MaterialUpdateMaterial(uint64 UpdateID, const FMaterial& Material);

// Also emits one event for each material returned by the component's GetUsedMaterials(), so primitives which the object cache failed to
// associate with the updated materials can be spotted. ScratchMaterials is reused across calls to avoid an allocation per component.
void MaterialUpdateComponentDirtied(uint64 UpdateID, const IPrimitiveComponent& Component, TArray<UMaterialInterface*>& ScratchMaterials);

void MaterialUpdateShaderMapsApplied(uint64 UpdateID, int32 NumMaterials, TConstArrayView<bool> UpdatedFeatureLevels);

// Emitted once the instance's uniform expressions have been recached and its static permutation reinitialized. The render proxy links the
// instance to the uniform expression cache invalidations which follow on the rendering thread.
void MaterialUpdateInstanceRecached(uint64 UpdateID, const UMaterialInstance& MaterialInstance);

// Called on the game thread by UpdateAllPrimitiveSceneInfosForScenes(). Returns the ID to pass to SceneUpdateExecuted() from the enqueued
// command, or 0 if the MaterialCache channel is disabled. The event records the ID of the innermost active update context, if any, e.g. for the
// render state teardown and recreation done by the context's global component contexts.
uint64 SceneUpdateEnqueued(int32 NumScenes);

// Must be called on the rendering thread after the scenes have processed their pending primitive additions and removals.
void SceneUpdateExecuted(uint64 SceneUpdateID);

}

#endif
