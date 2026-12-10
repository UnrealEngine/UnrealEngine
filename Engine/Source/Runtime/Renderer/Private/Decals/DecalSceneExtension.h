// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Decals/DecalRenderingCommon.h"
#include "PrimitiveComponentId.h"
#include "SceneExtensions.h"
#include "ScenePrimitiveDataRenderer.h"
#include "ScenePrimitiveId.h"
#include "SceneUniformBuffer.h"
#include "ShaderParameterMacros.h"

class FMaterialRenderProxy;
class UMaterialInterface;

/** Global decal settings shaders read beyond GPUScene (Scene.DecalSettings). Per-decal data lives in GPUScene only. */
BEGIN_SHADER_PARAMETER_STRUCT(FDecalSceneParameters, RENDERER_API)
	SHADER_PARAMETER(float, FadeScreenSizeMultiplier)
END_SHADER_PARAMETER_STRUCT()

DECLARE_SCENE_UB_STRUCT(FDecalSceneParameters, DecalSettings, RENDERER_API)

/**
 * Sort key policy of the mesh decal passes, shared by mesh decals and projected decals.
 *
 * Layout, most significant first:
 *   [63..44] priority, signed 20 bit, from TranslucencySortPriority (mesh decals) or SortOrder (projected decals),
 *            values outside [-2^19, 2^19 - 1] saturate
 *   [43]     kind, 0 for mesh decals, 1 for projected decals, so ties draw mesh decals first
 *   mesh decals:      [42..27] vertex shader hash, [26..0] pixel shader hash
 *   projected decals: [42] does not write normal (normal writers first), [41..25] blend description, larger
 *                     FDecalBlendDesc::Packed first (former order), [24..14] material hash,
 *                     [13..0] primitive tie break, low bits of the primitive component id. Keys that still collide are
 *                     ordered by persistent primitive index when the draw commands are sorted (FCompareFMeshDrawCommands)
 */
namespace DecalSortKey
{
	inline constexpr int32 PriorityBits = 20;
	inline constexpr int32 MinPriority = -(1 << (PriorityBits - 1));
	inline constexpr int32 MaxPriority = (1 << (PriorityBits - 1)) - 1;

	/** Maps a signed user priority to the unsigned priority field, preserving order and saturating. */
	uint64 EncodePriority(const int32 InPriority);

	/** Sort key of a mesh decal draw. */
	uint64 MakeMeshDecalKey(const int32 InPriority, const uint32 InVertexShaderHash, const uint32 InPixelShaderHash);

	/** Sort key of a projected decal draw. */
	uint64 MakeProjectedDecalKey(const int32 InSortOrder, const FDecalBlendDesc InBlendDesc, const uint32 InMaterialHash, const uint32 InTieBreak);

	/** Deterministic material hash for the projected key (stable across sessions, not a pointer). */
	uint32 GetMaterialHash(const FMaterialRenderProxy& InMaterialRenderProxy);
}

/** What the renderer reads of a decal primitive outside its own draws (path tracer list, owner rules, debug). */
struct FDecalPrimitiveData
{
	/** The material the decal renders with (the default decal material when the assigned one cannot render a decal). */
	const UMaterialInterface* Material = nullptr;
	/** The component the decal is drawn for (Niagara emitters), whose hidden and show-only listing and material updates it follows. */
	FPrimitiveComponentId VisibilityOwnerComponentId;
	int32 SortOrder = 0;
};

/**
 * Scene extension owning everything specific to projected (deferred) decals.
 *
 * Decals are FDecalSceneProxy primitives. The extension tracks them through the scene change sets in a sparse scene data
 * array (FDecalPrimitiveData, gone with the primitive), owns the sort key policy (DecalSortKey) and the stage rules, 
 * publishes global decal settings in the scene uniform buffer, gives the path tracer and the mobile renderer their decal list, 
 * and invalidates path traced output when decals change.
 */
class FDecalSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FDecalSceneExtension);

public:
	FDecalSceneExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene);

	//~ Begin ISceneExtension Interface.
	virtual ISceneExtensionUpdater* CreateUpdater() override;
	virtual ISceneExtensionRenderer* CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags) override;
	//~ End ISceneExtension Interface.

	/**
	 * All decal primitives of the scene, in id order. Only the render thread writes the decal array, in the scene
	 * update callbacks, so the render thread can iterate this without a sync.
	 */
	FScenePrimitiveData::TFilteredIdView GetDecalPrimitives() const;
	int32 GetNumDecals() const { return NumDecals; }
	bool IsDecalPrimitive(SceneData::FPrimitiveId InPrimitiveId) const;

	/** The data of a decal primitive, InPrimitiveId must be one (IsDecalPrimitive). Render thread. */
	const FDecalPrimitiveData& GetDecalPrimitiveData(SceneData::FPrimitiveId InPrimitiveId) const;

	/** Projected decal sort key of a decal primitive for a material resource (the mesh decal passes and the path tracer order their draws with it). */
	static uint64 GetSortKey(const int32 InSortOrder, const FPrimitiveComponentId InPrimitiveComponentId, const FMaterialRenderProxy& InMaterialRenderProxy, const FDecalBlendDesc InBlendDesc);

private:
	class FUpdater : public ISceneExtensionUpdater
	{
		DECLARE_SCENE_EXTENSION_UPDATER(FUpdater, FDecalSceneExtension);

	public:
		FUpdater(FDecalSceneExtension& InSceneExtension) : SceneExtension(InSceneExtension) {}

		//~ Begin ISceneExtensionUpdater Interface.
		virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override;
		virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override;
		//~ End ISceneExtensionUpdater Interface.

	private:
		FDecalSceneExtension& SceneExtension;
	};

	class FRenderer : public ISceneExtensionRenderer
	{
		DECLARE_SCENE_EXTENSION_RENDERER(FRenderer, FDecalSceneExtension);

	public:
		FRenderer(FSceneRendererBase& InSceneRenderer) : ISceneExtensionRenderer(InSceneRenderer) {}

		//~ Begin ISceneExtensionRenderer Interface.
		virtual void PreVisibilityTasks(FRDGBuilder& GraphBuilder) override;
		virtual void UpdateSceneUniformBuffer(FRDGBuilder& GraphBuilder, FSceneUniformBuffer& SceneUniforms) override;
		//~ End ISceneExtensionRenderer Interface.
	};

	/**
	 * Decal primitives drawn for another primitive component (Niagara emitters, FDecalPrimitiveData::VisibilityOwnerComponentId)
	 * have no component of their own for material updates to find, and cache the materials of that component. They
	 * re-cache their draw commands whenever the primitive of that component does (render thread, scene update).
	 */
	void RequestStaticMeshUpdatesWithOwners();

	/** An entry for each decal primitive of the scene. */
	FScenePrimitiveData::TDataArraySparse<FDecalPrimitiveData> DecalPrimitives;

	int32 NumDecals = 0;
};
