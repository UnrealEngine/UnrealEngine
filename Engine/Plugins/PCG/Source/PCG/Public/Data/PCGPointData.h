// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGBasePointData.h"
#include "Utils/PCGValueRange.h"

#include "Containers/StridedView.h"
#include "Math/GenericOctreePublic.h"
#include "Math/GenericOctree.h"

#include "PCGPointData.generated.h"

struct FPCGProjectionParams;

class AActor;

namespace PCGPointHelpers
{
	void Lerp(const FPCGPoint& A, const FPCGPoint& B, float Ratio, const UPCGMetadata* SourceMetadata, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata);
	void Bilerp(const FPCGPoint& X0Y0, const FPCGPoint& X1Y0, const FPCGPoint& X0Y1, const FPCGPoint& X1Y1, const UPCGMetadata* SourceMetadata, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata, float XFactor, float YFactor);
	void BilerpWithSnapping(const FPCGPoint& X0Y0, const FPCGPoint& X1Y0, const FPCGPoint& X0Y1, const FPCGPoint& X1Y1, const UPCGMetadata* SourceMetadata, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata, float XFactor, float YFactor);
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS

struct UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointRef instead") FPCGPointRef
{
	PCG_API FPCGPointRef(const FPCGPoint& InPoint);
	PCG_API FPCGPointRef(const FPCGPoint& InPoint, const FBox& InBoundsOverride);

	const FPCGPoint* Point;
	FBoxSphereBounds Bounds;
};

struct UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointRefSemantics instead") FPCGPointRefSemantics
{
	enum { MaxElementsPerLeaf = 16 };
	enum { MinInclusiveElementsPerNode = 7 };
	enum { MaxNodeDepth = 12 };

	typedef TInlineAllocator<MaxElementsPerLeaf> ElementAllocator;

	inline static const FBoxSphereBounds& GetBoundingBox(const FPCGPointRef& InPoint)
	{
		return InPoint.Bounds;
	}

	inline static const bool AreElementsEqual(const FPCGPointRef& A, const FPCGPointRef& B)
	{
		// TODO: verify if that's sufficient
		return A.Point == B.Point;
	}

	inline static void ApplyOffset(FPCGPointRef& InPoint)
	{
		ensureMsgf(false, TEXT("Not implemented"));
	}

	inline static void SetElementId(const FPCGPointRef& Element, FOctreeElementId2 OctreeElementID)
	{
	}
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

// TODO: Split this in "concrete" vs "api" class (needed for views)
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGPointData : public UPCGBasePointData
{
	GENERATED_BODY()

public:
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointOctree instead")
	typedef TOctree2<FPCGPointRef, FPCGPointRefSemantics> PointOctree;
PCG_API PRAGMA_ENABLE_DEPRECATION_WARNINGS

	//~Begin UObject Interface
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~End UObject Interface

	// Static helper to create an accessor on a data that doesn't yet exist, as accessors for point data don't rely on existing data.
	static PCG_API TUniquePtr<IPCGAttributeAccessor> CreateStaticAccessor(const FPCGAttributePropertySelector& InSelector, bool bQuiet = false);

	// Get the functions to the accessor factory
	static PCG_API FPCGAttributeAccessorMethods GetPointAccessorMethods();

	// ~Begin UPCGBasePointData interface
	virtual bool IsValidRef(const PCGPointOctree::FPointRef& InPointRef) const override { return Points.IsValidIndex(InPointRef.Index); }

	PCG_API virtual TArray<FTransform> GetTransformsCopy() const override;

	PCG_API virtual FPCGPointTransform::ValueRange GetTransformValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointDensity::ValueRange GetDensityValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointBoundsMin::ValueRange GetBoundsMinValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointBoundsMax::ValueRange GetBoundsMaxValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointColor::ValueRange GetColorValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointSteepness::ValueRange GetSteepnessValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointSeed::ValueRange GetSeedValueRange(bool bAllocate = true) override;
	PCG_API virtual FPCGPointMetadataEntry::ValueRange GetMetadataEntryValueRange(bool bAllocate = true) override;

	PCG_API virtual FPCGPointTransform::ConstValueRange GetConstTransformValueRange() const override;
	PCG_API virtual FPCGPointDensity::ConstValueRange GetConstDensityValueRange() const override;
	PCG_API virtual FPCGPointBoundsMin::ConstValueRange GetConstBoundsMinValueRange() const override;
	PCG_API virtual FPCGPointBoundsMax::ConstValueRange GetConstBoundsMaxValueRange() const override;
	PCG_API virtual FPCGPointColor::ConstValueRange GetConstColorValueRange() const override;
	PCG_API virtual FPCGPointSteepness::ConstValueRange GetConstSteepnessValueRange() const override;
	PCG_API virtual FPCGPointSeed::ConstValueRange GetConstSeedValueRange() const override;
	PCG_API virtual FPCGPointMetadataEntry::ConstValueRange GetConstMetadataEntryValueRange() const override;
	
	PCG_API virtual void MoveRange(int32 RangeStartIndex, int32 MoveToIndex, int32 NumElements) override;

	PCG_API virtual void CopyPointsTo(UPCGBasePointData* OutData, int32 ReadStartIndex, int32 WriteStartIndex, int32 Count) const override;
	// ~End UPCGBasePointData interface

	// ~Begin UPCGSpatialData interface
	virtual const UPCGPointData* ToPointData(FPCGContext* Context, const FBox& InBounds = FBox(EForceInit::ForceInit)) const override { return this; }
protected:
	PCG_API virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	// ~End UPCGSpatialData interface

public:
	UFUNCTION(BlueprintCallable, Category = SpatialData)
	const TArray<FPCGPoint>& GetPoints() const { return Points; }

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = SpatialData)
	TArray<FPCGPoint> GetPointsCopy() const { return Points; }

	virtual int32 GetNumPoints() const override { return Points.Num(); }

	PCG_API virtual void SetNumPoints(int32 InNumPoints, bool bInitializeValues = true) override;

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	PCG_API FPCGPoint GetPoint(int32 Index) const;

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	PCG_API void SetPoints(const TArray<FPCGPoint>& InPoints);

	PCG_API TArray<FPCGPoint>& GetMutablePoints();

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(5.6, "Use GetPointOctree instead")
	PCG_API const PointOctree& GetOctree() const;
	UE_DEPRECATED(5.6, "Use IsPointOctreeDirty instead")
	bool IsOctreeDirty() const { return bOctreeOldIsDirty; }
PRAGMA_ENABLE_DEPRECATION_WARNINGS

protected:
	void RebuildOctreeOld() const;

	virtual void DirtyCache() override
	{
		Super::DirtyCache();
		bOctreeOldIsDirty = true;
	}
	
	UPROPERTY()
	TArray<FPCGPoint> Points;

	mutable bool bOctreeOldIsDirty = true;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// deprecated
	mutable PointOctree Octree;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
};
