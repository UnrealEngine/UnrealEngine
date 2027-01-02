// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "RHIShaderPlatform.h"

#if WITH_EDITOR

class FMaterialShaderMapId;
class FXxHash64Builder;
class UMaterialFunctionInstance;
class UMaterialFunctionInterface;
class UObject;
class URuntimeVirtualTexture;
class USparseVolumeTexture;
class UTexture;
struct FGuid;
struct FMaterialCachedExpressionData;
struct FMaterialLayerPalette;
struct FMaterialParameterInfo;

/**
 * What a material layer palette adds to the shader map id of the instance that declares it. The translated code has one case per
 * palette entry, so the id holds everything that can change the code of a case, in palette order.
 */
class FMaterialLayerPaletteKey
{
public:
	/** Adds the entries of Palette and all that their code depends on to ShaderMapId. */
	static void AppendToShaderMapId(const FMaterialLayerPalette& Palette, EShaderPlatform ShaderPlatform, FMaterialShaderMapId& ShaderMapId);

	/**
	 * The shader files that expressions of the entries of Palette include, sorted, without those that don't exist. The cook records
	 * them, as the next incremental cook has to hash the files again.
	 */
	static TArray<FString> GatherIncludeFilePaths(const FMaterialLayerPalette& Palette, EShaderPlatform ShaderPlatform);

private:
	/** What a guid made by MakeHashGuid holds. */
	enum class EIdTag : uint32
	{
		/** The hash of the overrides along the instance chain of an entry that change its code. Ends the ids of the entry. */
		EntryStaticOverrides = 0,
		/** The number of layers and of blends. */
		EntryCounts = 1,
		/** The hash of the texture overrides of the function instances an entry calls. Only there if they have any. */
		DependencyTextureOverrides = 2,
	};

	/** Packs a 64 bit hash into a guid for FMaterialShaderMapId::ReferencedFunctions, tagged so that it never equals a state id. */
	static FGuid MakeHashGuid(uint64 Hash, EIdTag Tag);

	static void HashParameterInfo(FXxHash64Builder& Hasher, const FMaterialParameterInfo& Info);
	static void HashObjectPath(FXxHash64Builder& Hasher, const UObject* Object);

	/**
	 * Hashes what translation reads from Texture, a texture an override binds: its compile relevant state, which is the
	 * type of the texture in the code and its sampler type, its address modes, which a sampler taking them from the asset
	 * applies to LWC coordinates, whether it is a UDIM, which forces wrap, whether it is virtual textured, whether its
	 * format is HDR, which keeps its reads full precision, and the aspect ratio of its source, which a virtual texture
	 * sample reads. Not the texture itself, binding another texture with the same properties keeps the code.
	 */
	static void HashTextureCodeProperties(FXxHash64Builder& Hasher, const UTexture* Texture);

	/** Hashes what translation reads from Texture, a sparse volume texture an override binds: its address modes. */
	static void HashSparseVolumeTextureCodeProperties(FXxHash64Builder& Hasher, const USparseVolumeTexture* Texture);

	/** Hashes what translation reads from Texture, a runtime virtual texture an override binds: whether its page table is adaptive. */
	static void HashRuntimeVirtualTextureCodeProperties(FXxHash64Builder& Hasher, const URuntimeVirtualTexture* Texture);

	/** Hashes the overrides of Instance that bind textures of any kind, with what translation reads from those textures. */
	static void HashTextureCodeOverrides(FXxHash64Builder& Hasher, const UMaterialFunctionInstance& Instance);

	/**
	 * Hashes the overrides along the instance chain of Entry that change the code of its case, child first: the static
	 * switch and component mask overrides, the parameter collection and texture collection an override binds, and the
	 * properties of the texture, sparse volume texture and runtime virtual texture a texture override binds. The code reads
	 * a parameter collection by its index among the collections of the material, a virtual texture collection differently
	 * from a regular one, and a texture as its properties tell, see HashTextureCodeProperties.
	 */
	static uint64 HashInstanceChainCodeOverrides(const UMaterialFunctionInterface* Entry);

	/** The include files the analysis of the entries found, sorted, without those that don't exist. */
	static TArray<FString> GetExistingIncludeFilePaths(const FMaterialCachedExpressionData& PaletteData, EShaderPlatform ShaderPlatform);

	static void AppendEntryIds(const UMaterialFunctionInterface* Entry, TArray<FGuid>& InOutIds);
	static void AppendIds(const FMaterialLayerPalette& Palette, TArray<FGuid>& InOutIds);

	/**
	 * Adds every parameter collection that a function instance in the tree of Function overrides to. The cached data
	 * builder resolves overrides against the palette entry only, so an override set by a nested function instance would
	 * be missed. Taking all of them can add a collection that an outer override shadows, which only costs an extra
	 * shader map id entry.
	 */
	static void AddFunctionInstanceCollectionOverrides(FMaterialCachedExpressionData& CachedData, UMaterialFunctionInterface* Function);
};

#endif // WITH_EDITOR
