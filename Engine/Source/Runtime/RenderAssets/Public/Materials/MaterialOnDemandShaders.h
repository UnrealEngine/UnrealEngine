// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RHIShaderPlatform.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API RENDERASSETS_API

class FMaterial;
class FMaterialShaderMap;
struct FMaterialShaders;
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
 * A request to compile shaders of a material again (IMaterialOnDemandShaderProvider::RequestRecompile). It holds no reference to the material,
 * so it can be recorded while the material is known to be valid and made later, when it may be gone.
 */
struct FMaterialRecompileRequest
{
	/** The game thread finds the material's resource through it. */
	FWeakObjectPtr MaterialInterface;
	/** Only compared, never dereferenced. */
	const FMaterial* Material = nullptr;
	EShaderPlatform ShaderPlatform = SP_NumPlatforms;
	const FVertexFactoryType* VertexFactoryType = nullptr;
	TArray<const FShaderType*, TInlineAllocator<2>> ShaderTypes;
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

	/**
	 * Requests that the material's shaders of these types for the vertex factory (or the material's own if null), which come from a cooked shader map,
	 * be compiled again, e.g. for the editor-only data that cooked shaders lack. The caller uses the cooked ones meanwhile.
	 */
	virtual void RequestRecompile(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType, TConstArrayView<const FShaderType*> ShaderTypes) {}

	/** As RequestRecompile, for a recorded request. */
	virtual void RequestRecompile(const FMaterialRecompileRequest& Request) {}
};

namespace UE::MaterialOnDemandShaders
{
	/**
	 * The provider of the shaders that cooked shader maps lack, or null: ODSC while it handles requests, otherwise the cooked editor's own
	 * in editors that render (r.CookedEditor.OnDemandShaders). Callable from any thread.
	 */
	UE_API IMaterialOnDemandShaderProvider* GetProvider();
	UE_API void SetProviderGetter(IMaterialOnDemandShaderProvider* (*InGetter)());

#if WITH_EDITOR
	/**
	 * If any of the shaders, which FMaterial::TryGetShaders got for the vertex factory, comes from a cooked shader map,
	 * requests that they be compiled again. Callable from any rendering thread.
	 */
	UE_API void RequestRecompileOfCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType, const FMaterialShaders& Shaders);

	/**
	 * The request that RequestRecompileOfCookedShaders would make, or nothing if none of the shaders comes from a cooked shader map, for callers
	 * that record it to make it later (IMaterialOnDemandShaderProvider::RequestRecompile). Callable from any rendering thread.
	 */
	UE_API TOptional<FMaterialRecompileRequest> MakeRecompileRequestForCookedShaders(const FMaterial& Material, const FVertexFactoryType* VertexFactoryType,
		const FMaterialShaders& Shaders);
#endif
}

#undef UE_API
