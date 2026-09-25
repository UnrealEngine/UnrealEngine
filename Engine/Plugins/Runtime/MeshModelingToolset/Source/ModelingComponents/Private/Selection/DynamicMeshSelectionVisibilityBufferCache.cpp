// Copyright Epic Games, Inc. All Rights Reserved.

#include "Selection/DynamicMeshSelectionVisibilityBufferCache.h"

#include "RenderGraphBuilder.h"
#include "RenderingThread.h"

namespace UE::Geometry
{

namespace DynamicMeshSelectionVisibilityBufferCacheLocals
{

[[nodiscard]] static TRefCountPtr<FRDGPooledBuffer> ConvertToExternalBufferOrNull(FRDGBuilder& InOutGraphBuilder, FRDGBufferRef InBuffer)
{
	return InBuffer != nullptr ? InOutGraphBuilder.ConvertToExternalBuffer(InBuffer) : nullptr;
}

[[nodiscard]] static FRDGBufferRef RegisterExternalBufferOrNull(FRDGBuilder& InOutGraphBuilder, const TRefCountPtr<FRDGPooledBuffer>& InBuffer)
{
	return InBuffer.IsValid() ? InOutGraphBuilder.RegisterExternalBuffer(InBuffer) : nullptr;
}

} // namespace DynamicMeshSelectionVisibilityBufferCacheLocals

using namespace DynamicMeshSelectionVisibilityBufferCacheLocals;

void FDynamicMeshSelectionVisibilityBufferCache::Reset()
{
	check(IsInGameThread());

	ENQUEUE_RENDER_COMMAND(DynamicMeshSelectionResetVisibilityBufferCache)(
		[Cache = AsShared()](FRHICommandListImmediate&)
		{
			Cache->VisibilityBufferPerViewKey.Reset();
		});
}

void FDynamicMeshSelectionVisibilityBufferCache::Store_RenderThread(
	FRDGBuilder& InOutGraphBuilder,
	uint32 InViewKey,
	const FDynamicMeshSelectables::FSelectionMode& InMode,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer)
{
	check(IsInRenderingThread());

	if (InViewKey == 0 || InVisibilityBuffer.IsValid() == false)
	{
		return;
	}

	FCachedVisibilityBuffer& Cached = VisibilityBufferPerViewKey.FindOrAdd(InViewKey);
	Cached.Mode = InMode;
	Cached.TriangleIndex = InOutGraphBuilder.ConvertToExternalTexture(InVisibilityBuffer.TriangleIndex);
	Cached.VertexPositionsPerTriangleCorner = InOutGraphBuilder.ConvertToExternalBuffer(InVisibilityBuffer.VertexPositionsPerTriangleCorner);
	Cached.VertexPositionPerPoint = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.VertexPositionPerPoint);
	Cached.VertexPositionPairPerLine = ConvertToExternalBufferOrNull(InOutGraphBuilder, InVisibilityBuffer.VertexPositionPairPerLine);
	Cached.LocalToClip = InVisibilityBuffer.LocalToClip;
	Cached.LocalViewOrigin = InVisibilityBuffer.LocalViewOrigin;
	Cached.LocalViewDirection = InVisibilityBuffer.LocalViewDirection;
	Cached.bPerspective = InVisibilityBuffer.bPerspective;
	Cached.PixelSpace = InVisibilityBuffer.PixelSpace;
}

FDynamicMeshSelectionVisibilityBuffer FDynamicMeshSelectionVisibilityBufferCache::Register_RenderThread(
	FRDGBuilder& InOutGraphBuilder, uint32 InViewKey, const FDynamicMeshSelectables::FSelectionMode& InMode) const
{
	check(IsInRenderingThread());

	FDynamicMeshSelectionVisibilityBuffer Result;

	const FCachedVisibilityBuffer* Cached = VisibilityBufferPerViewKey.Find(InViewKey);
	if (Cached == nullptr || Cached->Mode != InMode)
	{
		return Result;
	}

	Result.TriangleIndex = InOutGraphBuilder.RegisterExternalTexture(Cached->TriangleIndex);
	Result.VertexPositionsPerTriangleCorner = InOutGraphBuilder.RegisterExternalBuffer(Cached->VertexPositionsPerTriangleCorner);
	Result.VertexPositionPerPoint = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->VertexPositionPerPoint);
	Result.VertexPositionPairPerLine = RegisterExternalBufferOrNull(InOutGraphBuilder, Cached->VertexPositionPairPerLine);
	Result.LocalToClip = Cached->LocalToClip;
	Result.LocalViewOrigin = Cached->LocalViewOrigin;
	Result.LocalViewDirection = Cached->LocalViewDirection;
	Result.bPerspective = Cached->bPerspective;
	Result.PixelSpace = Cached->PixelSpace;
	return Result;
}

} // namespace UE::Geometry
