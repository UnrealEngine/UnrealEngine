// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITOR

#include "Containers/SharedString.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataValueId.h"

struct FMeshDescriptionCacheId;
struct FStaticMeshSourceModel;

namespace UE::DerivedData { class IRequestOwner; }

namespace UE::StaticMesh
{

/**
 * Derives the cache key for a static mesh source mesh description record from its content
 * identity. The record layout schema version is folded into the key here (bump the schema GUID
 * in the implementation to orphan old records); the identity itself stays a pure content
 * identity so it can also feed derived build key composition.
 */
ENGINE_API DerivedData::FCacheKey MakeMeshDescriptionCacheKey(const FMeshDescriptionCacheId& CacheId);

/** Value holding the serialized FMeshDescription payload, byte-identical to the committed bulk data payload. */
ENGINE_API const DerivedData::FValueId& GetMeshDescriptionValueId();

/**
 * Value holding the compact binary metadata required to deserialize the payload (archive
 * versioning captured at commit time) plus derived info (triangle/vertex counts, bounds) usable
 * without decompressing the payload. A value rather than record meta because record meta is
 * policy-skippable while this is required for correctness.
 */
ENGINE_API const DerivedData::FValueId& GetMeshDescriptionMetaValueId();

/**
 * Stores the committed source mesh description of the given source model as a content-addressed
 * cache record in the "StaticMeshDescription" bucket, keyed by
 * FMeshDescriptionBulkData::GetUnversionedCacheId. Does nothing for empty mesh descriptions
 * (generated LODs).
 *
 * The record is assembled synchronously (the only part that touches the source model), then an
 * asynchronous existence probe is issued on the provided request owner, with the put chained
 * from its completion callback on a miss — the payload upload is skipped whenever the record
 * already exists, and nothing blocks on the cache. Pass a Blocking owner and Wait() for
 * deterministic completion (tests), or KeepAlive() the owner for fire-and-forget production;
 * the asynchronous work captures only owned buffers, never the source model.
 *
 * Producer only: the record is not consumed by anything yet; the Nanite and LOD build cache
 * entries that chain off the mesh description identity are its intended consumers.
 */
ENGINE_API void PutMeshDescriptionCacheRecord(
	DerivedData::IRequestOwner& Owner,
	const FSharedString& Name,
	const FStaticMeshSourceModel& SourceModel);

} // namespace UE::StaticMesh

#endif // WITH_EDITOR
