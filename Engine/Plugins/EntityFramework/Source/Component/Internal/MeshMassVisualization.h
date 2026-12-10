// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SceneComponent.h"
#include "HAL/IConsoleManager.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "SceneGraph.detail_mode.gen.h"

/*
 * Includes the Mass fragment types: a module that includes this header needs MassEngine among its dependencies.
 */

namespace UE::SceneGraph::MeshVisualization
{

/**
 * The detail mode the world renders at: r.DetailMode, an EDetailMode value (DM_Low 0, DM_Medium 1, DM_High 2, DM_Epic 3) that the effects
 * quality scalability levels set, per project and platform. Read from the variable itself rather than the cached scalability values, which a
 * variable sink refreshes at the end of the frame and which lag one change behind when read from inside the scalability change delegate. Epic
 * (every mesh allowed) when the variable is missing.
 */
inline int32 GetWorldDetailMode()
{
	static const IConsoleVariable* DetailModeCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DetailMode"));
	return ensureMsgf(DetailModeCVar != nullptr, TEXT("Failed to find r.DetailMode console variable")) ? DetailModeCVar->GetInt() : static_cast<int32>(Edetail_mode::Epic);
}

// ShouldAddToWorld compares a mesh's Verse detail_mode with r.DetailMode (EDetailMode) by value
static_assert(static_cast<int32>(Edetail_mode::Low) == DM_Low &&
			  static_cast<int32>(Edetail_mode::Medium) == DM_Medium &&
			  static_cast<int32>(Edetail_mode::High) == DM_High &&
			  static_cast<int32>(Edetail_mode::Epic) == DM_Epic,
			  "ShouldAddToWorld compares a mesh's detail_mode with the world detail mode by value, and the entity metadata copies detail_mode into EDetailMode by value: their values must stay equal");

/**
 * Whether a mesh component with InSource's values is added to the world, as far as those values decide: enabled, and its DetailMode at most
 * the world's (GetWorldDetailMode). The live path also needs an implementation: a factory registered under the asset's exact class name, and
 * bWantsImplementation. The static mesh factory creates the Mass implementation only when Mass rendering is enabled and the world hosts Mass
 * entities (else FMeshEntityComponentImpl_Static, which publishes no Mass fragment), and the Mass implementation then publishes a
 * visualization only for a UStaticMesh asset and when ShouldPublishMassVisualization is true. InSource is a verse::mesh_component (the live path, RefreshWorldPresence) or any type with the same getters, as for
 * BuildMassVisualization: one rule for both. The result changes with the scalability settings: evaluate it again when they change.
 */
template <typename TMeshSource>
bool ShouldAddToWorld(const TMeshSource& InSource)
{
	return InSource.GetEnabled() && static_cast<int32>(InSource.GetDetailMode()) <= GetWorldDetailMode();
}

/**
 * Whether a mesh component with InSource's values gets a Mass visualization fragment, once added to the world (ShouldAddToWorld) with a
 * UStaticMesh asset: visible, or invisible but casting a hidden shadow or affecting indirect lighting while hidden, the two flags
 * FMassPrimitiveRenderStateHelper::ShouldCreateRenderState honors on a hidden primitive. When false the live Mass path publishes no visualization fragment.
 * InSource is a verse::mesh_component or any type with the same getters, as for ShouldAddToWorld.
 */
template <typename TMeshSource>
bool ShouldPublishMassVisualization(const TMeshSource& InSource)
{
	return InSource.IsVisible() || InSource.GetCastHiddenShadow() || InSource.GetAffectIndirectLightingWhileHidden();
}

/**
 * Fills the fields of a Mass visualization fragment that a mesh component sets, from InSource: a verse::mesh_component (the live Mass path,
 * FMeshEntityComponentImpl_Mass::BuildVisualizationMeshFragment) or any type with the same getters, so that equal values give equal values in
 * the fields it fills. MeshDrawCommandStatsCategory is not one of them: the live path sets it from the component's runtime stats category. Call
 * only when ShouldPublishMassVisualization is true. The other fields of OutFragment are left as they are: pass a default fragment.
 */
template <typename TMeshSource>
void BuildMassVisualization(const TMeshSource& InSource, FMassVisualizationMeshFragment& OutFragment)
{
	// An invisible mesh passes ShouldPublishMassVisualization only to keep its hidden shadow or hidden indirect lighting, so it is not drawn.
	OutFragment.HiddenInGame = InSource.GetHiddenInGame() || !InSource.IsVisible();
	OutFragment.CastShadow = InSource.GetCastShadow();
	OutFragment.CastShadowAsTwoSided = InSource.GetCastShadowAsTwoSided();
	OutFragment.CastHiddenShadow = InSource.GetCastHiddenShadow();
	OutFragment.AffectDynamicIndirectLighting = InSource.GetAffectDynamicIndirectLighting();
	OutFragment.AffectIndirectLightingWhileHidden = InSource.GetAffectIndirectLightingWhileHidden();
	OutFragment.ReceivesDecals = InSource.GetReceivesDecals();
	// An int64 on the component, an int32 in the fragment: a value out of range wraps
	OutFragment.TranslucencySortPriority = static_cast<int32>(InSource.GetTranslucencySortPriority());
	OutFragment.NeverDistanceCull = InSource.GetNeverDistanceCull();
	// The desc mappings ignore MaxDrawDistance under NeverDistanceCull, so a nonzero value only splits the fragment
	OutFragment.MaxDrawDistance = InSource.GetNeverDistanceCull() ? 0.0f : InSource.GetMaxDrawDistance();
	OutFragment.CastFarShadow = InSource.GetCastFarShadow();
	OutFragment.CastInsetShadow = InSource.GetCastInsetShadow();
	OutFragment.CastContactShadow = InSource.GetCastContactShadow();
	OutFragment.RenderCustomDepth = InSource.GetRenderCustomDepth();
	OutFragment.CustomDepthStencilValue = InSource.GetCustomDepthStencilValue();
	OutFragment.LightingChannels = InSource.GetLightingChannels();
	OutFragment.VisibleInReflections = InSource.GetVisibleInReflections();
	OutFragment.VisibleInRayTracing = InSource.GetVisibleInRayTracing();
	OutFragment.EvaluateWorldPositionOffset = InSource.GetEvaluateWorldPositionOffset();
	// WPO disable distance has no effect while WPO evaluation is off, so zero it to avoid splitting Mass ISM groups
	OutFragment.WorldPositionOffsetDisableDistance = InSource.GetEvaluateWorldPositionOffset() ? InSource.GetWorldPositionOffsetDisableDistance() : 0;
}

} // namespace UE::SceneGraph::MeshVisualization
