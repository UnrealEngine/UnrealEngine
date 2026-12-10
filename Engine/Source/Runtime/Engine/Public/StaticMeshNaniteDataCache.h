// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

#include "DerivedDataCacheKey.h"
#include "DerivedDataValueId.h"

class ITargetPlatform;
class UStaticMesh;

namespace UE::StaticMesh
{

/**
 * Computes the cache key for a static mesh's Nanite build record (bucket "NaniteMesh").
 * Returns false when the mesh does not use the Nanite build for this platform — Nanite disabled,
 * or a non-Nanite target whose fallback and ray tracing proxy are unreduced — in which case no
 * record exists and the monolithic key carries no Nanite contribution.
 *
 * The key covers everything that shapes the Nanite build output: the builder version, the input
 * mesh description identities (LOD0 and hi-res), the Nanite settings, the LOD0 build settings
 * and section material indices baked into the build, and, for assemblies, the same inputs of
 * every referenced part (parts are rebuilt from part source data). Requires Nanite assembly
 * references to be cached (UStaticMesh::HasCachedNaniteAssemblyReferences) and must only be
 * called once key inputs are frozen, i.e. after the pre-build normalization block in
 * UStaticMesh::CacheDerivedData.
 */
ENGINE_API bool TryMakeNaniteMeshCacheKey(const ITargetPlatform* TargetPlatform, const UStaticMesh* Mesh, DerivedData::FCacheKey& OutKey);

/** The bucket holding Nanite build records. */
ENGINE_API const DerivedData::FCacheBucket& GetNaniteMeshCacheBucket();

/** Value holding the serialized Nanite::FResources (root data, hierarchy, page states; streaming pages skipped). */
ENGINE_API const DerivedData::FValueId& GetNaniteResourcesValueId();

/** Value holding the Nanite streaming pages; the Nanite streamer chunk-fetches against this value. */
ENGINE_API const DerivedData::FValueId& GetNaniteStreamingDataValueId();

/** Value holding the serialized fallback mesh output (Nanite::IBuilderModule::FOutputMeshData). */
ENGINE_API const DerivedData::FValueId& GetNaniteFallbackMeshValueId();

/** Value holding the serialized ray tracing fallback mesh output, when generated. */
ENGINE_API const DerivedData::FValueId& GetNaniteRayTracingFallbackMeshValueId();

/**
 * Value holding the compact binary build outputs the consumer needs on a record hit but cannot
 * recompute without redoing input preparation: the Nanite input mesh's source bounds and the
 * compressed-size estimates. These are read back, so they are a value, not record metadata.
 * (Purely descriptive info — a schema tag and which values were produced — lives in the record
 * metadata via SetMeta instead, and is never relied upon to read back.)
 */
ENGINE_API const DerivedData::FValueId& GetNaniteBuildInfoValueId();

} // namespace UE::StaticMesh

#endif // WITH_EDITOR
