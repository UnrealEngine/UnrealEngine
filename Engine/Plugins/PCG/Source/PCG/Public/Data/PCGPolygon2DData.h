// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGPolyLineData.h"

#include "PCGPointData.h"

#include "Curve/GeneralPolygon2.h"

#include "PCGPolygon2DData.generated.h"

/** Data representing a single 2D polygon with a 3D transform (for spatial operations). */
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGPolygon2DData : public UPCGPolyLineData
{
	GENERATED_BODY()

public:
	// ~Begin UObject interface
	PCG_API virtual void Serialize(FArchive& InArchive) override;
	// ~End UObject interface

	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Polygon2D; }
	// @todo_pcg: supported domain ids.. elements?
	PCG_API virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	// ~Begin UPCGSpatialData interface
	virtual int GetDimension() const override { return 2; }
	PCG_API virtual FBox GetBounds() const override;
	PCG_API virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	PCG_API virtual bool ProjectPoint(const FTransform& Transform, const FBox& Bounds, const FPCGProjectionParams& Params, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;

protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	// @todo_pcg: initialize target metadata?
	// ~End UPCGSpatialData interface

public:
	// ~Begin UPCGSpatialDataWithPointCache interface
	PCG_API virtual const UPCGPointData* CreatePointData(FPCGContext* Context) const override;
	PCG_API virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	// ~End UPCGSpatialDataWithPointCache interface

	// ~Begin UPCGPolyLineData interface - all these functions will return world space information (e.g. including scale, ...) unless specified
	PCG_API virtual FTransform GetTransform() const override { return Transform; }
	PCG_API virtual int GetNumSegments() const override;
	PCG_API virtual double GetSegmentLength(int SegmentIndex) const override;
	PCG_API virtual FVector GetLocationAtAlpha(float Alpha) const override;
	PCG_API virtual FTransform GetTransformAtAlpha(float Alpha) const override;
	PCG_API virtual FTransform GetTransformAtDistance(int SegmentIndex, double Distance, bool bWorldSpace = true, FBox* OutBounds = nullptr) const override;
	PCG_API virtual float GetInputKeyAtDistance(int SegmentIndex, double Distance) const override;
	PCG_API virtual double GetDistanceAtSegmentStart(int SegmentIndex) const override;
	// @todo_pcg: write metadata to point + get const vertices entry keys
	// ~End UPCGPolyLineData interface

	// @todo_pcg maybe static create attribute accessor methods if we support elements
public:
	const UE::Geometry::FGeneralPolygon2d& GetPolygon() const { return Polygon; }

	void SetPolygon(const UE::Geometry::FGeneralPolygon2d& InPolygon);
	void SetPolygon(UE::Geometry::FGeneralPolygon2d&& InPolygon);
	void SetTransform(const FTransform& InTransform, bool bCheckWinding = false);

protected:
	const UPCGBasePointData* CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const;

private:
	void UpdateMappings();

protected:
	// Note: can't be a property
	UE::Geometry::FGeneralPolygon2d Polygon;

	UPROPERTY()
	FTransform Transform;

private:
	TMap<int, TPair<int, int>> SegmentIndexToSegmentAndHoleIndices;
	int SegmentCount = 0;
};