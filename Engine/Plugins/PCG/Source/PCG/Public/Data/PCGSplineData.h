// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/InterpCurve.h"
#include "PCGPolyLineData.h"
#include "PCGProjectionData.h"
#include "PCGSplineStruct.h"
#include "Elements/PCGProjectionParams.h"

#include "PCGSplineData.generated.h"

class UPCGSpatialData;

class USplineComponent;
class UPCGSurfaceData;

namespace PCGSplineData
{
	const FName ControlPointDomainName = "ControlPoints";
}

UCLASS(BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGSplineData : public UPCGPolyLineData
{
	GENERATED_BODY()

public:
	UPCGSplineData();

	/**
	 * Initialize a spline data from a Spline Component.
	 */
	UFUNCTION(BlueprintCallable, Category = "SplineData", meta = (DisplayName = "Initialize From Spline Component"))
	void Initialize(const USplineComponent* InSpline);

	/**
	 * Initialize a spline data
	 * @param InSplinePoints       List of control points.
	 * @param bInClosedLoop        If the spline is closed or not.
	 * @param InTransform          Transform of the spline
	 * @param InOptionalEntryKeys  Optional list of metadata entry keys to setup for the control points. Need to the same size as the number of control points.
	 */
	void Initialize(const TArray<FSplinePoint>& InSplinePoints, bool bInClosedLoop, const FTransform& InTransform, TArray<PCGMetadataEntryKey> InOptionalEntryKeys = {});

	/**
	 * Initialize a spline data
	 * @param InSplinePoints       List of control points.
	 * @param bInClosedLoop        If the spline is closed or not.
	 * @param InTransform          Transform of the spline
	 * @param InOptionalEntryKeys  Optional list of metadata entry keys to setup for the control points. Need to the same size as the number of control points.
	 */
	UFUNCTION(BlueprintCallable, Category = "SplineData", meta = (DisplayName = "Initialize From Spline Points", AutoCreateRefTerm = "InOptionalEntryKeys"))
	void K2_Initialize(const TArray<FSplinePoint>& InSplinePoints, bool bInClosedLoop, const FTransform& InTransform, TArray<int64> InOptionalEntryKeys);
	
	void Initialize(const FPCGSplineStruct& InSplineStruct);
	void ApplyTo(USplineComponent* InSpline) const;

	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Spline; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;

	// To be enabled when we are sure Default translate well from Data to Elements (or we have a path for deprecation)
	//virtual FPCGMetadataDomainID GetDefaultMetadataDomainID() const override { return PCGMetadataDomainID::Elements; }
	virtual TArray<FPCGMetadataDomainID> GetAllSupportedMetadataDomainIDs() const override { return {PCGMetadataDomainID::Data, PCGMetadataDomainID::Elements}; }
	virtual FPCGMetadataDomainID GetMetadataDomainIDFromSelector(const FPCGAttributePropertySelector& InSelector) const override;
	virtual bool SetDomainFromDomainID(const FPCGMetadataDomainID& InDomainID, FPCGAttributePropertySelector& InOutSelector) const;
	// ~End UPCGData interface

	//~Begin UPCGPolyLineData interface
	virtual FTransform GetTransform() const override;
	virtual int GetNumSegments() const override;
	virtual FVector::FReal GetSegmentLength(int SegmentIndex) const override;
	virtual FVector GetLocationAtDistance(int SegmentIndex, FVector::FReal Distance, bool bWorldSpace = true) const override;
	virtual FTransform GetTransformAtDistance(int SegmentIndex, FVector::FReal Distance, bool bWorldSpace = true, FBox* OutBounds = nullptr) const override;
	virtual FVector::FReal GetCurvatureAtDistance(int SegmentIndex, FVector::FReal Distance) const override;
	virtual float GetInputKeyAtDistance(int SegmentIndex, FVector::FReal Distance) const override;
	virtual void GetTangentsAtSegmentStart(int SegmentIndex, FVector& OutArriveTangent, FVector& OutLeaveTangent) const override;
	virtual FVector::FReal GetDistanceAtSegmentStart(int SegmentIndex) const override;
	virtual FVector GetLocationAtAlpha(float Alpha) const override;
	virtual FTransform GetTransformAtAlpha(float Alpha) const override;
	virtual bool IsClosed() const override { return SplineStruct.bClosedLoop; }
	virtual void WriteMetadataToPoint(float InputKey, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const;
	//~End UPCGPolyLineData interface
	
	/** Static helper to create an accessor on a data that doesn't yet exist, as accessors for spline data don't rely on existing data. */
	static TUniquePtr<IPCGAttributeAccessor> CreateStaticAccessor(const FPCGAttributePropertySelector& InSelector, bool bQuiet = false);

	// Get the functions to the accessor factory
	static FPCGAttributeAccessorMethods GetSplineAccessorMethods();

	//~Begin UPCGSpatialDataWithPointCache interface
	virtual const UPCGPointData* CreatePointData(FPCGContext* Context) const override;
	virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	//~End UPCGSpatialDataWithPointCache interface

	//~Begin UPCGSpatialData interface
	virtual FBox GetBounds() const override;
	virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	virtual UPCGSpatialData* ProjectOn(FPCGContext* InContext, const UPCGSpatialData* InOther, const FPCGProjectionParams& InParams = FPCGProjectionParams()) const override;
protected:
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

	virtual void CopySplineData(UPCGSplineData* InCopy) const;

	const UPCGBasePointData* CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const;

	UFUNCTION(BlueprintCallable, Category = "SplineData")
	TArray<FSplinePoint> GetSplinePoints() const;

	UFUNCTION(BlueprintCallable, Category = "SplineData")
	TArray<int64> GetMetadataEntryKeysForSplinePoints() const;

public:
	// Minimal data needed to replicate the behavior from USplineComponent
	UPROPERTY()
	FPCGSplineStruct SplineStruct;

protected:
	UPROPERTY()
	FBox CachedBounds = FBox(EForceInit::ForceInit);
};

/* The projection of a spline onto a surface. */
UCLASS(MinimalAPI, BlueprintType, ClassGroup=(Procedural))
class UPCGSplineProjectionData : public UPCGProjectionData
{
	GENERATED_BODY()

public:
	PCG_API void Initialize(const UPCGSplineData* InSourceSpline, const UPCGSpatialData* InTargetSurface, const FPCGProjectionParams& InParams);

	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Spline; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	const UPCGSplineData* GetSpline() const;
	const UPCGSpatialData* GetSurface() const;

	//~Begin UPCGSpatialData interface
	virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	//~End UPCGSpatialData interface

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = SpatialData)
	FInterpCurveVector2D ProjectedPosition;

protected:
	FVector2D Project(const FVector& InVector) const;

	//~Begin UPCGSpatialData interface
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface
};
