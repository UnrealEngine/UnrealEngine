// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#define UE_API RENDERASSETS_API

class FMaterialRenderProxy;
class UClass;
class UMaterialInterface;
class UObject;
class UTexture;
enum EShaderPlatform : uint16;
namespace EMaterialQualityLevel { enum Type : uint8; }
struct FLinearColor;
struct FMaterialCachedTexturesSamplingInfo;
struct FMemoryImageMaterialParameterInfo;
struct FMeshUVChannelInfo;
using FHashedMaterialParameterInfo = FMemoryImageMaterialParameterInfo;

/**
 * What a scene proxy needs from a material at runtime, independent of the object providing it.
 * UMaterialInterface implements this; the point of separating it out is that an implementation which
 * isn't a UMaterialInterface can still be rendered.
 *
 * GetRenderProxy() is the only member the render thread may call, and it has to be re-queried per draw
 * instead of cached: cached draw data holds the IMaterial, not the proxy.
 *
 * Pointers are non-owning. Implementers are UObjects (GetUObject()), and a storing site keeps the object
 * alive the same way it would a UMaterialInterface*.
 *
 * Only state that a runtime material can actually own belongs here, which in practice means the render
 * proxy and things derived from parameter values. Anything that would need a different shader if it
 * changed (blend mode, shading model, usage flags, whether WPO is used) is fixed by the asset, so it is
 * queried on GetSourceAsset() instead and is the same for every runtime material sharing that asset.
 */
class IMaterial
{
public:
	virtual ~IMaterial() = default;

	/**
	 * Resolves an object to the runtime material it implements, null when it is not one. The inverse of
	 * GetUObject() for code that receives materials through UObject-typed channels and cannot name the
	 * implementing types. A UMaterialInterface resolves to itself; other implementers register their class.
	 * Callable from any thread once registration is complete.
	 *
	 * The result lives only as long as the object: hold the object through a reflected reference and
	 * re-resolve at use rather than caching the IMaterial*. Editor reference replacement retargets only
	 * reflected references, so across a reinstancing a cached raw pointer keeps aiming at the replaced
	 * object.
	 */
	static UE_API IMaterial* FromObject(UObject* Object);

	/**
	 * Registers a class whose instances implement IMaterial, with the cast from an instance to its IMaterial
	 * base. Call during module startup, before any FromObject resolution runs anywhere: the registry is read
	 * unguarded. FromObject invokes the resolver only for objects that are IsA(Class), so the resolver can
	 * down-cast statically.
	 */
	static UE_API void RegisterImplementer(UClass* Class, IMaterial* (*InResolve)(UObject*));

	/** Removes a class registered with RegisterImplementer. Call during module shutdown, once nothing resolves objects anymore. */
	static UE_API void UnregisterImplementer(UClass* Class);

	/** The object implementing this material. */
	virtual UObject* GetUObject() = 0;
	virtual const UObject* GetUObject() const = 0;

	/**
	 * The asset this renders with, and the place to ask anything the asset decides. A UMaterialInterface
	 * returns itself, so it is never null; an implementation whose asset has not resolved returns null,
	 * which is why scene proxy sections substitute the default material at construction.
	 */
	virtual UMaterialInterface* GetSourceAsset() = 0;
	virtual const UMaterialInterface* GetSourceAsset() const = 0;

	/**
	 * Render-thread callable, re-queried per draw. Null is legal - an implementation whose asset has
	 * not resolved cannot render yet - and callers fall back the same way they do for a null material.
	 */
	virtual FMaterialRenderProxy* GetRenderProxy() const = 0;

	/** Textures this material samples and at what density; depends on its texture parameter values. */
	virtual TSharedPtr<const FMaterialCachedTexturesSamplingInfo> GetCachedTexturesSamplingInfo() const = 0;

	/** The textures this material currently samples; reflects texture parameter values. */
	virtual void GetUsedTextures(TArray<UTexture*>& OutTextures, TOptional<EMaterialQualityLevel::Type> InSpecificQualityLevel = TOptional<EMaterialQualityLevel::Type>(), TOptional<EShaderPlatform> InSpecificShaderPlatform = TOptional<EShaderPlatform>()) const = 0;

	/** Streaming density for a sampled texture; a dynamic instance remaps densities for textures swapped in by texture parameters. */
	virtual float GetTextureDensity(FName TextureName, const FMeshUVChannelInfo& UVChannelData) const = 0;

	/**
	 * The current value of a named parameter as the renderer resolves it: the runtime override when one
	 * is set, else the asset chain's value. Returns false when this material has no such parameter.
	 */
	virtual bool GetScalarParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, float& OutValue, bool bOveriddenOnly = false) const = 0;
	virtual bool GetVectorParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, FLinearColor& OutValue, bool bOveriddenOnly = false) const = 0;
	virtual bool GetTextureParameterValue(const FHashedMaterialParameterInfo& ParameterInfo, UTexture*& OutValue, bool bOveriddenOnly = false) const = 0;
};

#undef UE_API
