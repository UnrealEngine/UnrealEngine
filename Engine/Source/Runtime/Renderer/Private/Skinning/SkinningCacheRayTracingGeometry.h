// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RHIDefinitions.h"

#if RHI_RAYTRACING
#include "RayTracingGeometry.h"

namespace UE::SkinningCache::Private
{
	class FSkinnedRayTracingGeometry final : public FRayTracingGeometry
	{
	public:
		virtual void InitResource(FRHICommandListBase& RHICmdList) override;

		/** Builds are requested by the cache (initial builds and refits), not at creation. */
		virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
	};

	class FRayTracingGeometryPool
	{
	public:
		~FRayTracingGeometryPool();

		/** A geometry over the entry at VertexBufferOffset of VertexBuffer, from the LOD's template; INDEX_NONE when creation fails. */
		int32 Create(
			FRHICommandListBase& RHICmdList,
			const FRayTracingGeometryInitializer& Template,
			FRHIBuffer* VertexBuffer,
			uint32 VertexBufferOffset,
			int32 LODIndex,
			uint32 Slot);

		void Release(int32 Index);

		const FSkinnedRayTracingGeometry& Get(int32 Index) const
		{
			return *Geometries[Index];
		}

		FSkinnedRayTracingGeometry& Get(int32 Index)
		{
			return *Geometries[Index];
		}

		uint64 GetBytes() const
		{
			return Bytes;
		}

	private:
		TSparseArray<TUniquePtr<FSkinnedRayTracingGeometry>> Geometries;
		uint64 Bytes = 0;
	};
}
#endif
