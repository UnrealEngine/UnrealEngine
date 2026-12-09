// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGPolyLineData.h"

#include "PCGLandscapeSplineData.generated.h"

class UPCGSpatialData;

class ULandscapeSplinesComponent;

USTRUCT()
struct FPCGDataTypeInfoLandscapeSpline : public FPCGDataTypeInfoPolyline
{
	GENERATED_BODY()

	PCG_DECLARE_LEGACY_TYPE_INFO(EPCGDataType::LandscapeSpline)
};

UCLASS(MinimalAPI, BlueprintType, ClassGroup=(Procedural))
class UPCGLandscapeSplineData : public UPCGPolyLineData
{
	GENERATED_BODY()
public:
	PCG_API void Initialize(ULandscapeSplinesComponent* InSplineComponent);

	// ~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	// ~End UObject interface

	// ~Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPCGDataTypeInfoLandscapeSpline)
	PCG_API virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	//~Begin UPCGPolyLineData interface
	PCG_API virtual FTransform GetTransform() const override;
	PCG_API virtual int GetNumSegments() const override;
	PCG_API virtual FVector::FReal GetSegmentLength(int SegmentIndex) const override;
	PCG_API virtual FTransform GetTransformAtDistance(int SegmentIndex, FVector::FReal Distance, bool bWorldSpace = true, FBox* OutBounds = nullptr) const override;
	PCG_API virtual FVector::FReal GetCurvatureAtDistance(int SegmentIndex, FVector::FReal Distance) const override;
	PCG_API virtual float GetInputKeyAtDistance(int SegmentIndex, FVector::FReal Distance) const override;
	PCG_API virtual void GetTangentsAtSegmentStart(int SegmentIndex, FVector& OutArriveTangent, FVector& OutLeaveTangent) const override;
	PCG_API virtual FVector::FReal GetDistanceAtSegmentStart(int SegmentIndex) const override;
	PCG_API virtual FVector GetLocationAtAlpha(float Alpha) const override;
	PCG_API virtual FTransform GetTransformAtAlpha(float Alpha) const override;
	//~End UPCGPolyLineData interface

	//~Begin UPCGSpatialDataWithPointCache interface
	PCG_API virtual const UPCGPointData* CreatePointData(FPCGContext* Context) const override;
	PCG_API virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	//~End UPCGSpatialDataWithPointCache interface

	//~Begin UPCGSpatialData interface
	PCG_API virtual FBox GetBounds() const override;
	PCG_API virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
protected:
	PCG_API virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

	PCG_API const UPCGBasePointData* CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const;

	/** Recompute the reparameterization of the spline by distance. */
	PCG_API void UpdateReparamTable();

	/** Get the index of the first interp point before a given distance. Also computes the Alpha describing how far (in [0, 1]) the sample is between the left and right points. */
	PCG_API void GetInterpPointAtDistance(int SegmentIndex, FVector::FReal Distance, int32& OutPointIndex, bool bComputeAlpha, FVector::FReal& OutAlpha) const;

protected:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = SourceData)
	TWeakObjectPtr<ULandscapeSplinesComponent> Spline;

	/** Reparameterization of the spline by distance. Useful to query the InputKey at arbitrary distance. */
	FInterpCurveFloat ReparamTable;

	bool CheckSpline() const;
	mutable bool bLoggedInvalidSpline = false;
};
