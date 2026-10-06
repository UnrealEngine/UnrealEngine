// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Math/Box2D.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "RendererInterface.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/DynamicMeshSelectionPixelSpace.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"

namespace UE::Geometry
{

class FDynamicMeshSelectionVisibilityBufferCache
	: public TSharedFromThis<FDynamicMeshSelectionVisibilityBufferCache, ESPMode::ThreadSafe>
{
public:
	struct FMarqueeQuery
	{
		uint32 ViewKey = 0;

		FBox2D ViewportBounds = FBox2D(ForceInit);
		TOptional<TArray<FVector2D>> ViewportPolygon;

		bool bIncludeOccluded = false;
	};

	void Reset();

	void Store_RenderThread(
		FRDGBuilder& InOutGraphBuilder,
		uint32 InViewKey,
		const FDynamicMeshSelectables::FSelectionMode& InMode,
		const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer);

	FDynamicMeshSelectionVisibilityBuffer Register_RenderThread(
		FRDGBuilder& InOutGraphBuilder, uint32 InViewKey, const FDynamicMeshSelectables::FSelectionMode& InMode) const;

	TArray<uint64> QueryMarquee(
		const FDynamicMeshSelectables::FSelectionMode& InMode,
		const FDynamicMeshSelectableModeData& InModeData,
		const FMarqueeQuery& InMarqueeQuery) const;

	FDynamicMeshSelectableBitMaskGPURef MakeMarqueeMask(
		const FDynamicMeshSelectables::FSelectionMode& InMode,
		const FDynamicMeshSelectableModeData& InModeData,
		const FMarqueeQuery& InMarqueeQuery) const;

private:
	struct FCachedVisibilityBuffer
	{
		FDynamicMeshSelectables::FSelectionMode Mode;

		TRefCountPtr<IPooledRenderTarget> TriangleIndex;
		TRefCountPtr<FRDGPooledBuffer> VertexPositionsPerTriangleCorner;
		TRefCountPtr<FRDGPooledBuffer> VertexPositionPerPoint;
		TRefCountPtr<FRDGPooledBuffer> VertexPositionPairPerLine;

		TRefCountPtr<FRDGPooledBuffer> FrontFacingPointMask;
		TRefCountPtr<FRDGPooledBuffer> FrontFacingLineMask;
		TRefCountPtr<FRDGPooledBuffer> FrontFacingFaceMask;

		FMatrix44f LocalToClip = FMatrix44f::Identity;

		FVector3f LocalViewOrigin = FVector3f::ZeroVector;
		FVector3f LocalViewDirection = FVector3f::ForwardVector;
		bool bPerspective = true;
		bool bShowBackFaces = true;

		FDynamicMeshSelectionPixelSpace PixelSpace;
	};

	TMap<uint32, FCachedVisibilityBuffer> VisibilityBufferPerViewKey;
};

using FDynamicMeshSelectionVisibilityBufferCacheRef = TSharedRef<FDynamicMeshSelectionVisibilityBufferCache, ESPMode::ThreadSafe>;
using FDynamicMeshSelectionVisibilityBufferCachePtr = TSharedPtr<FDynamicMeshSelectionVisibilityBufferCache, ESPMode::ThreadSafe>;

} // namespace UE::Geometry
