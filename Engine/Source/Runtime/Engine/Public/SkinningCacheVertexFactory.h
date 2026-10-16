// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LocalVertexFactory.h"

class FColorVertexBuffer;
struct FStaticMeshVertexBuffers;

/** Local vertex factory whose draws read each instance's skinned vertices from the skinning cache (same vertex factory type: no shaders of its own). */
class FSkinningCacheVertexFactory final : public FLocalVertexFactory
{
public:
	FSkinningCacheVertexFactory(ERHIFeatureLevel::Type InFeatureLevel, const char* InDebugName)
		: FLocalVertexFactory(InFeatureLevel, InDebugName)
	{
	}

	/** An initialized vertex factory for a LOD's static streams, and the draw layout of its cache entries. */
	static ENGINE_API TUniquePtr<FSkinningCacheVertexFactory> Create(
		FRHICommandListBase& RHICmdList,
		ERHIFeatureLevel::Type FeatureLevel,
		const char* DebugName,
		const FStaticMeshVertexBuffers& StaticVertexBuffers,
		const FColorVertexBuffer* ColorVertexBuffer);

	/** The draw reads the skinning cache. */
	static ENGINE_API bool IsSkinningCacheDraw(const FVertexFactory* VertexFactory);

	/** The position-only streams hold the bind pose: their draws read cached vertices through manual vertex fetch. */
	virtual bool SupportsPositionOnlyStream() const override
	{
		return SupportsManualVertexFetch(GetFeatureLevel()) && FLocalVertexFactory::SupportsPositionOnlyStream();
	}

	virtual bool SupportsPositionAndNormalOnlyStream() const override
	{
		return SupportsManualVertexFetch(GetFeatureLevel()) && FLocalVertexFactory::SupportsPositionAndNormalOnlyStream();
	}
};
