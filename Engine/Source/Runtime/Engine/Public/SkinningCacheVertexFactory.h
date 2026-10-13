// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LocalVertexFactory.h"

/** Local vertex factory whose draws read each instance's skinned vertices from the skinning cache (same vertex factory type: no shaders of its own). */
class FSkinningCacheVertexFactory final : public FLocalVertexFactory
{
public:
	FSkinningCacheVertexFactory(ERHIFeatureLevel::Type InFeatureLevel, const char* InDebugName)
		: FLocalVertexFactory(InFeatureLevel, InDebugName)
	{
	}

	ENGINE_API void SetSkinningCacheDrawLayout(uint32 NumVertices);

	/** The draw reads the skinning cache. */
	static ENGINE_API bool IsSkinningCacheDraw(const FVertexFactory* VertexFactory);

	/** The position-only streams hold the bind pose. */
	virtual bool SupportsPositionOnlyStream() const override
	{
		return false;
	}

	virtual bool SupportsPositionAndNormalOnlyStream() const override
	{
		return false;
	}
};
