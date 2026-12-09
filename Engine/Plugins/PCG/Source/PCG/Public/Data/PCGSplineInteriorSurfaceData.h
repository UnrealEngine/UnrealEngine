// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "Data/PCGSurfaceData.h"
#include "Data/PCGSplineStruct.h"
#include "Helpers/PCGSplineInteriorSurface.h"

#include "Polygon2.h"

#include <atomic>

#include "PCGSplineInteriorSurfaceData.generated.h"

class UPCGSpatialData;
class UPCGSplineData;
struct FPCGProjectionParams;

/**
* Represents a surface implicitly using the top-down 2D projection of a closed spline.
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGSplineInteriorSurfaceData : public UPCGSurfaceData
{
	GENERATED_BODY()

public:
	PCG_API void Initialize(FPCGContext* Context, const UPCGSplineData* InSplineData, EPCGSplineInteriorSurfaceProjectionMethod InProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::MeanValueCoordinates);

	// ~Begin UObject interface
	virtual void PostLoad() override;
	// ~End UObject interface

	// ~Begin UPCGData interface
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	//~Begin UPCGSpatialData interface
	virtual FBox GetBounds() const override { return CachedBounds; }
	virtual FBox GetStrictBounds() const override { return CachedBounds; }
	virtual bool IsBounded() const override { return !!CachedBounds.IsValid; }
	virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	virtual bool ProjectPoint(const FTransform& InTransform, const FBox& InBounds, const FPCGProjectionParams& InParams, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	virtual bool HasNonTrivialTransform() const override { return true; }
protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

public:
	// ~Begin UPCGSpatialDataWithPointCache interface
	virtual const UPCGPointData* CreatePointData(FPCGContext* Context) const override;
	virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	// ~End UPCGConcreteDataWithPointCache interface

protected:
	/** Recompute cached data used for sampling. */
	void CacheData(FPCGContext* Context);

	/** Returns the interior surface, building it if necessary. */
	const FPCGSplineInteriorSurface& GetSurface(const FPCGContext* Context = nullptr) const;

	/** Builds the interior surface. */
	void BuildSurface(const FPCGContext* Context) const;

	/** True if the given location falls in the top-down projection of the polygon given by our cached spline points. */
	bool PointInsidePolygon(const FTransform& InTransform, const FBox& InBounds) const;

	const UPCGBasePointData* CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const;

protected:
	/** Minimal data needed to replicate the behavior from USplineComponent. */
	UPROPERTY()
	FPCGSplineStruct SplineStruct;

	/** Determines how the height of the surface is computed from the spline. */
	UPROPERTY()
	EPCGSplineInteriorSurfaceProjectionMethod ProjectionMethod = EPCGSplineInteriorSurfaceProjectionMethod::InverseDistanceWeighting;

	UPROPERTY(Transient)
	FBox CachedBounds = FBox(EForceInit::ForceInit);

	/** Cached list of points to describe the polygon given by the spline. */
	UPROPERTY(Transient)
	TArray<FVector> CachedSplinePoints;

	UE_DEPRECATED(5.8, "Not filled anymore, use CachedPolygon2D")
	UPROPERTY(Transient)
	TArray<FVector2D> CachedSplinePoints2D;

	/** Cached polygon given by the spline. */
	UE::Geometry::FPolygon2d CachedPolygon2D;

	/**
	 * Edges of the cached polygon, grouped by the horizontal bands they overlap. Testing if a location is inside of the polygon
	 * then only visits the edges of its band, instead of every edge.
	 */
	struct FPolygonBands
	{
		double MinY = 0.0;
		double InvBandSize = 0.0;

		/** Index of the first edge of each band in Edges, with one extra entry for the end of the last band. */
		TArray<int32> Offsets;

		/** Edges of every band, one band after the other. An edge is the index of the vertex it ends at. */
		TArray<int32> Edges;
	};

	FPolygonBands CachedPolygonBands;

	/**
	 * Cached surface spanning the cached spline points, to read through GetSurface only. It is built on the first query and not with the rest
	 * of the cached data, since building it can be costly and loaded data is often never queried.
	 */
	mutable FPCGSplineInteriorSurface CachedSurface;
	mutable std::atomic<bool> bCachedSurfaceIsBuilt = false;
	mutable PCG::FLock CachedSurfaceLock;

#if WITH_EDITORONLY_DATA
	/** Flag that indicates when we need to recompute our cached information. Preferable to serializing data that can be recreated on demand. */
	UPROPERTY(Transient)
	bool bNeedsToCache = true;
#endif
};
