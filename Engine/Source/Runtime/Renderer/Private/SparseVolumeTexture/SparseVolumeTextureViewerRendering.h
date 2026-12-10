// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneExtensions.h"

class FScene;
class FSceneRenderer;
class FRDGBuilder;
struct FMinimalSceneTextures;
struct FSceneTextures;
struct FScreenPassTexture;
class FSparseVolumeTextureViewerSceneProxy;

/** The sparse volume texture viewers of a scene. */
class FSparseVolumeTextureViewerSceneExtension final : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FSparseVolumeTextureViewerSceneExtension);

public:
	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	/** Game thread: the viewer is added / removed on the render thread. */
	void AddSparseVolumeTextureViewer(FSparseVolumeTextureViewerSceneProxy* SVTV);
	void RemoveSparseVolumeTextureViewer(FSparseVolumeTextureViewerSceneProxy* SVTV);

	/** Render thread. */
	TConstArrayView<FSparseVolumeTextureViewerSceneProxy*> GetSparseVolumeTextureViewers() const { return SparseVolumeTextureViewers; }

private:
	TArray<FSparseVolumeTextureViewerSceneProxy*> SparseVolumeTextureViewers;
};


void AddSparseVolumeTextureViewerRenderPass(FRDGBuilder& GraphBuilder, FSceneRenderer& SceneRenderer, FSceneTextures& SceneTextures);

