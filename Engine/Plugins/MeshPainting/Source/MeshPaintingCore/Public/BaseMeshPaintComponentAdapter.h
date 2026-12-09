// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IMeshPaintComponentAdapter.h"
#include "Spatial/MeshAABBTree3.h"
#include "Templates/PimplPtr.h"
#include "UObject/GCObject.h"

#define UE_API MESHPAINTINGCORE_API

/** Base mesh paint geometry adapter. */
class FBaseMeshPaintComponentAdapter : public IMeshPaintComponentAdapter, public FGCObject, public TSharedFromThis<FBaseMeshPaintComponentAdapter>
{
public:
	/** Start IMeshPaintGeometryAdapter Overrides */
	UE_API virtual bool Initialize() override;
	UE_API virtual const TArray<FVector>& GetMeshVertices() const override;
	UE_API virtual const TArray<uint32>& GetMeshIndices() const override;
	UE_API virtual void GetVertexPosition(int32 VertexIndex, FVector& OutVertex) const override;
	UE_API virtual TArray<uint32> SphereIntersectTriangles(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing) const override;
	UE_API virtual void FindTrianglesInSphere(const FVector& ComponentSpaceCenter, const double ComponentSpaceRadius, TArray<uint32>& InOutTriangles) const override;
	UE_API virtual void GetInfluencedVertexIndices(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing, TSet<int32> &InfluencedVertices) const override;
	UE_API virtual void GetInfluencedVertexData(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing, TArray<TPair<int32, FVector>>& OutData) const override;
	UE_API virtual TArray<FVector> SphereIntersectVertices(const float ComponentSpaceSquaredBrushRadius, const FVector& ComponentSpaceBrushPosition, const FVector& ComponentSpaceCameraPosition, const bool bOnlyFrontFacing) const override;
	UE_API virtual bool RayIntersectAdapter(UE::Geometry::FIndex3i& HitTriangle, FVector& HitPosition, const FVector Start, const FVector End) const override;
	/** End IMeshPaintGeometryAdapter Overrides */

	virtual FString GetReferencerName() const override
	{
		return TEXT("FBaseMeshPaintComponentAdapter");
	}

	virtual bool InitializeVertexData() = 0;
protected:
	UE_API bool BuildAccelerationStructure();
protected:
	/** Index and Vertex data populated by derived classes in InitializeVertexData */
	TArray<FVector> MeshVertices;
	TArray<uint32> MeshIndices;
	/** Accelerates ray and sphere queries. Null if it failed to build, in which case queries take a slow path. */
	TPimplPtr<class FMeshPaintAccelerationStructure> AccelerationStructure;
};

#undef UE_API
