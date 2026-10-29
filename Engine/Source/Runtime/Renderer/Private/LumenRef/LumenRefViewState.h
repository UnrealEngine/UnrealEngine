// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RendererInterface.h"
#include "RenderGraphResources.h"

class FLumenRefWorldCacheState
{
public:
	TRefCountPtr<FRDGPooledBuffer> CacheHashTable;
	TRefCountPtr<FRDGPooledBuffer> CacheHeader;
	TRefCountPtr<FRDGPooledBuffer> CacheData;
	TRefCountPtr<FRDGPooledBuffer> CacheMaterial;
	TRefCountPtr<FRDGPooledBuffer> CacheLighting;
	TRefCountPtr<FRDGPooledBuffer> CacheDebugData;

	uint32 MaxCacheEntries = 0;
	EPixelFormat CacheLightingFormat = PF_Unknown;
	FVector3d UpdateOrigin = FVector3d(0.0, 0.0, 0.0);

	void SafeRelease()
	{
		CacheHashTable.SafeRelease();
		CacheHeader.SafeRelease();
		CacheData.SafeRelease();
		CacheMaterial.SafeRelease();
		CacheLighting.SafeRelease();
		CacheDebugData.SafeRelease();

		MaxCacheEntries = 0;
		CacheLightingFormat = PF_Unknown;
		UpdateOrigin = FVector3d(0.0, 0.0, 0.0);
	}

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

class FLumenRefViewState
{
public:
	FLumenRefWorldCacheState WorldCache;

	void SafeRelease()
	{
		WorldCache.SafeRelease();
	}

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};