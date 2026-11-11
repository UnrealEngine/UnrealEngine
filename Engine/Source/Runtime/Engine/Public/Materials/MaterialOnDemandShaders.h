// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FMaterial;
class FMaterialShaderMap;
class FShaderPipelineType;
class FShaderType;
class FVertexFactoryType;

/** Shaders that FMaterial::TryGetShaders couldn't find in a cooked shader map. */
struct FMaterialOnDemandShaderRequest
{
	const FMaterial& Material;
	const FMaterialShaderMap& ShaderMap;
	const FVertexFactoryType* VertexFactoryType;
	/** Set for a shader pipeline request, whose stages are ShaderTypes. */
	const FShaderPipelineType* PipelineType;
	TConstArrayView<const FShaderType*> ShaderTypes;
	int32 PermutationId;
};

/**
 * Supplies the shaders that cooked shader maps lack: ODSC on cooked clients, the cooked editor's own compiles.
 * FMaterial::TryGetShaders calls it from any rendering thread, and the caller falls back until the shaders arrive.
 */
class IMaterialOnDemandShaderProvider
{
public:
	virtual ~IMaterialOnDemandShaderProvider() = default;

	/** Whether shaders the map has are requested anyway (ODSC iteration). */
	virtual bool ShouldForceRecompile(const FMaterialShaderMap& ShaderMap, const FMaterial& Material) const { return false; }

	/** Whether the caller falls back while a request is pending, even when the map has the shader. */
	virtual bool FallBackWhileRequestPending() const { return false; }

	/** Whether the shaders were already requested, or won't be supplied. */
	virtual bool IsRequestPending(const FMaterialOnDemandShaderRequest& Request) const = 0;

	/** Requests the shaders. */
	virtual void RequestShaders(const FMaterialOnDemandShaderRequest& Request) = 0;
};

namespace UE::MaterialOnDemandShaders
{
	/**
	 * The provider of the shaders that cooked shader maps lack, or null: ODSC while it handles requests, otherwise the cooked editor's own
	 * in editors that render (r.CookedEditor.OnDemandShaders). Callable from any thread.
	 */
	ENGINE_API IMaterialOnDemandShaderProvider* GetProvider();
}
