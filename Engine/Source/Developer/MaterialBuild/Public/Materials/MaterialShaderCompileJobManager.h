// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "ShaderCompileJobManager.h"
#include "Templates/RefCounting.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

class FMaterial;
class FMaterialShaderMap;

/**
 * Finalizes compiled material shader maps: validates the finished jobs, hands them to the compiling shader map, assigns
 * finished maps to their materials and saves complete ones to the DDC. Compiled global shaders go into the global shader map.
 * A host whose world renders the materials derives from it to update what uses them.
 */
class FMaterialShaderCompileJobManager : public FShaderCompileJobManager
{
public:
	UE_API virtual ~FMaterialShaderCompileJobManager() override;

protected:
	// Exported because a subclass in another module that doesn't override these has a vtable that refers to them.
	UE_API virtual void ProcessCompiledShaderMaps(TMap<int32, FShaderMapFinalizeResults>& CompiledShaderMaps, float TimeBudget) override;
	UE_API virtual const TCHAR* GetCompilingShaderMapName(int32 ShaderMapId, bool& bOutSpecialEngineMaterial) const override;

	/**
	 * Receives the materials whose game thread shader map changed; the map is null for a failed compile.
	 * An override must pass them to ApplyMaterialShaderMaps before anything reads their shader maps.
	 */
	virtual void OnMaterialShaderMapsUpdated(TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>& MaterialsToUpdate) = 0;

	/** Runs after compiled global shaders were added to the global shader map. */
	virtual void OnGlobalShadersCompiled() {}

	/** Sets the shader maps on the materials' render resources and notifies each material. MaterialUpdateID is the render tracing ID of the update, or 0. */
	UE_API static void ApplyMaterialShaderMaps(TMap<TRefCountPtr<FMaterial>, TRefCountPtr<FMaterialShaderMap>>& MaterialsToUpdate, uint64 MaterialUpdateID);
};

#undef UE_API

#endif // WITH_EDITOR
