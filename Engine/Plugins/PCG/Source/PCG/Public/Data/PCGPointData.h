// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGBasePointData.h"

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

namespace PCGPointDataConstants
{
	const FName ActorReferenceAttribute = TEXT("ActorReference");
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS

struct PCG_API UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointRef instead") FPCGPointRef
{
	FPCGPointRef(const FPCGPoint& InPoint);
	FPCGPointRef(const FPCGPoint& InPoint, const FBox& InBoundsOverride);

	const FPCGPoint* Point;
	FBoxSphereBounds Bounds;
};

struct PCG_API UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointRefSemantics instead") FPCGPointRefSemantics
{
	enum { MaxElementsPerLeaf = 16 };
	enum { MinInclusiveElementsPerNode = 7 };
	enum { MaxNodeDepth = 12 };

	typedef TInlineAllocator<MaxElementsPerLeaf> ElementAllocator;

	FORCEINLINE static const FBoxSphereBounds& GetBoundingBox(const FPCGPointRef& InPoint)
	{
		return InPoint.Bounds;
	}

	FORCEINLINE static const bool AreElementsEqual(const FPCGPointRef& A, const FPCGPointRef& B)
	{
		// TODO: verify if that's sufficient
		return A.Point == B.Point;
	}

	FORCEINLINE static void ApplyOffset(FPCGPointRef& InPoint)
	{
		ensureMsgf(false, TEXT("Not implemented"));
	}

	FORCEINLINE static void SetElementId(const FPCGPointRef& Element, FOctreeElementId2 OctreeElementID)
	{
	}
};

PRAGMA_ENABLE_DEPRECATION_WARNINGS

// TODO: Split this in "concrete" vs "api" class (needed for views)
UCLASS(BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGPointData : public UPCGBasePointData
{
	GENERATED_BODY()

public:
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(5.6, "Use PCGPointOctree::FPointOctree instead")
	typedef TOctree2<FPCGPointRef, FPCGPointRefSemantics> PointOctree;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	//~Begin UObject Interface
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~End UObject Interface

	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Point; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	// Static helper to create an accessor on a data that doesn't yet exist, as accessors for point data don't rely on existing data.
	static TUniquePtr<IPCGAttributeAccessor> CreateStaticAccessor(const FPCGAttributePropertySelector& InSelector, bool bQuiet = false);

	// Get the functions to the accessor factory
	static FPCGAttributeAccessorMethods GetPointAccessorMethods();

	// ~Begin UPCGBasePointData interface
	virtual bool IsValidRef(const PCGPointOctree::FPointRef& InPointRef) const override { return Points.IsValidIndex(InPointRef.Index); }

	virtual TArray<FTransform> GetTransformsCopy() const override;

	virtual const FTransform& GetTransform(int32 InPointIndex) const override;
	virtual float GetDensity(int32 InPointIndex) const override;
	virtual const FVector& GetBoundsMin(int32 InPointIndex) const override;
	virtual const FVector& GetBoundsMax(int32 InPointIndex) const override;
	virtual const FVector4& GetColor(int32 InPointIndex) const override;
	virtual float GetSteepness(int32 InPointIndex) const override;
	virtual int32 GetSeed(int32 InPointIndex) const override;
	virtual int64 GetMetadataEntry(int32 InPointIndex) const override;

	virtual FBoxSphereBounds GetDensityBounds(int32 InPointIndex) const override;
	virtual FBox GetLocalDensityBounds(int32 InPointIndex) const override;
	virtual FBox GetLocalBounds(int32 InPointIndex) const override;
	virtual FVector GetLocalCenter(int32 InPointIndex) const override;
	virtual FVector GetExtents(int32 InPointIndex) const override;
	virtual FVector GetScaledExtents(int32 InPointIndex) const override;
	virtual FVector GetLocalSize(int32 InPointIndex) const override;
	virtual FVector GetScaledLocalSize(int32 InPointIndex) const override;
	// ~End UPCGBasePointData interface

	// ~Begin UPCGSpatialData interface
	virtual int GetDimension() const override { return 0; }
	virtual FBox GetBounds() const override;
	virtual const UPCGPointData* ToPointData(FPCGContext* Context, const FBox& InBounds = FBox(EForceInit::ForceInit)) const { return this; }
	virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	virtual bool ProjectPoint(const FTransform& InTransform, const FBox& InBounds, const FPCGProjectionParams& InParams, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;

protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	// ~End UPCGSpatialData interface

	// ~Begin UPCGData interface
	virtual bool SupportsFullDataCrc() const override { return true; }
	// ~End UPCGData interface

public:
	/** Initializes a single point based on the given actor */
	void InitializeFromActor(AActor* InActor, bool* bOutOptionalSanitizedTagAttributeName = nullptr);

	/** Adds a single point based on the given actor */
	void AddSinglePointFromActor(AActor* InActor, bool* bOutOptionalSanitizedTagAttributeName = nullptr);

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	const TArray<FPCGPoint>& GetPoints() const { return Points; }

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = SpatialData)
	TArray<FPCGPoint> GetPointsCopy() const { return Points; }

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	virtual int32 GetNumPoints() const override { return Points.Num(); }

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	bool IsEmpty() const { return Points.IsEmpty(); }

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	FPCGPoint GetPoint(int32 Index) const;

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	void SetPoints(const TArray<FPCGPoint>& InPoints);

	UFUNCTION(BlueprintCallable, Category = SpatialData)
	void CopyPointsFrom(const UPCGPointData* InData, const TArray<int>& InDataIndices);

	/** Make a pass on Metadata to flatten parenting and only keep entries used by points. */
	virtual void Flatten() override;

	TArray<FPCGPoint>& GetMutablePoints();
	
	/** Get the dirty status of the Octree. Note that the Point Octree can be rebuilt from another thread, so this info can be invalidated at anytime. */
	virtual bool IsPointOctreeDirty() const { return bOctreeIsDirty; }
	virtual const PCGPointOctree::FPointOctree& GetPointOctree() const override;

	bool ProjectPoint(const FTransform& InTransform, const FBox& InBounds, const FPCGProjectionParams& InParams, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata, bool bUseBounds) const;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(5.6, "Use GetPointOctree instead")
	const PointOctree& GetOctree() const;
	UE_DEPRECATED(5.6, "Use IsPointOctreeDirty instead")
	bool IsOctreeDirty() const { return bOctreeOldIsDirty; }
PRAGMA_ENABLE_DEPRECATION_WARNINGS

protected:
	void RebuildOctreeOld() const;
	void RebuildOctree() const;
	void RecomputeBounds() const;

	UPROPERTY()
	TArray<FPCGPoint> Points;

	mutable FCriticalSection CachedDataLock;
	mutable PCGPointOctree::FPointOctree PCGPointOctree;
	mutable FBox Bounds; // TODO: review if this needs to be threadsafe
	mutable bool bBoundsAreDirty = true;
	mutable bool bOctreeOldIsDirty = true;
	mutable bool bOctreeIsDirty = true;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// deprecated
	mutable PointOctree Octree;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
};
