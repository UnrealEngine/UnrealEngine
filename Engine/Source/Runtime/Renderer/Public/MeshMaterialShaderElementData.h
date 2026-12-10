// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshMaterialShader.h"

class FPrimitiveSceneProxy;
class FSceneView;
struct FMeshBatch;

/** FMeshMaterialShader's per-mesh uniform buffers, filled in from the view's distance cull fade and LOD dither state. */
class FMeshMaterialShaderElementData : public FMeshMaterialShaderElementDataBase
{
public:
	RENDERER_API void InitializeMeshMaterialData();
	RENDERER_API void InitializeMeshMaterialData(const FSceneView* SceneView, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, const FMeshBatch& RESTRICT MeshBatch, int32 StaticMeshId, bool bAllowStencilDither);
	RENDERER_API void InitializeMeshMaterialData(const FSceneView* SceneView, const FPrimitiveSceneProxy* RESTRICT PrimitiveSceneProxy, int32 StaticMeshId, bool bDitheredLODTransition, bool bAllowStencilDither);
};
