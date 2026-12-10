// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIDefinitions.h"
#include "Rendering/NaniteResources.h"

class UStaticMesh;

/**
 * Nanite-specific portion of a static mesh's derived render data: the encoded Nanite resources
 * plus the Nanite-derived metadata (fallback availability and size estimates). Owned by
 * FStaticMeshRenderData and always allocated alongside it; HasValidNaniteData distinguishes
 * meshes that actually built Nanite data from those carrying an empty container.
 *
 * Splitting this out of FStaticMeshRenderData aligns the runtime representation with the derived
 * data cache decomposition: this type is the unit that the Nanite cache record stores and
 * fetches independently of the LOD render data.
 */
class FStaticMeshNaniteData
{
public:
	ENGINE_API FStaticMeshNaniteData();
	ENGINE_API ~FStaticMeshNaniteData();

	FStaticMeshNaniteData(const FStaticMeshNaniteData&) = delete;
	FStaticMeshNaniteData& operator=(const FStaticMeshNaniteData&) = delete;

	/** Nanite resource data: root pages, cluster hierarchy, and streaming page state. */
	Nanite::FResources Resources;

	/**
	 * True when the derived data contains a renderable non-Nanite LOD0. Serialized by
	 * FStaticMeshRenderData inside its packed render data flags byte, whose layout the render
	 * data owns (it packs non-Nanite flags into the same byte).
	 */
	bool bHasNaniteFallbackMesh = false;

#if WITH_EDITORONLY_DATA
	/**
	 * Mirror of NaniteSettings.GenerateFallback, used by HasNaniteFallbackMesh when the owning
	 * UStaticMesh is not reachable.
	 */
	bool bForceGenerateNaniteFallbackMesh = false;

	/** Estimate of total compressed size of Nanite data, streaming and non-streaming included. */
	uint64 EstimatedNaniteTotalCompressedSize = 0;

	/** Estimate of compressed size of Nanite streaming data. */
	uint64 EstimatedNaniteStreamingCompressedSize = 0;

	/** Diagnostic per-category GPU byte breakdown of the built Nanite data. */
	Nanite::FNaniteMeshDataStats NaniteMeshDataStats;
#endif

	/**
	 * Serializes the Nanite resource payload. The caller (FStaticMeshRenderData::Serialize)
	 * positions this within its stream and serializes the metadata fields above directly, so the
	 * derived data layout is owned by the render data.
	 */
	ENGINE_API void Serialize(FArchive& Ar, UStaticMesh* Owner, bool bCooked);

	ENGINE_API void InitResources(const UStaticMesh* Owner);
	ENGINE_API bool ReleaseResources();

	/** True when Nanite resource data was built for this mesh. */
	ENGINE_API bool HasValidNaniteData() const;

	/**
	 * Whether a renderable non-Nanite LOD0 exists for the shader platform (emulated as always present in editor builds).
	 * Precondition: only valid to call when HasValidNaniteData() returns true (asserts otherwise).
	 */
	ENGINE_API bool HasNaniteFallbackMesh(EShaderPlatform ShaderPlatform) const;

	ENGINE_API void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const;
};
