// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSpatialData.h"

#include "PCGProjectionData.generated.h"

/**
* Generic projection class (A projected onto B) that intercepts spatial queries
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup=(Procedural))
class UPCGProjectionData : public UPCGSpatialDataWithPointCache
{
	GENERATED_BODY()
public:
	PCG_API void Initialize(const UPCGSpatialData* InSource, const UPCGSpatialData* InTarget, const FPCGProjectionParams& InProjectionParams);

	// ~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	// ~End UObject interface

	const FPCGProjectionParams& GetProjectionParams() const { return ProjectionParams; }

	// ~Begin UPCGData interface
	PCG_API virtual FPCGCrc ComputeCrc(bool bFullDataCrc) const override;
	PCG_API virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	//~Begin UPCGSpatialData interface
	PCG_API virtual int GetDimension() const override;
	PCG_API virtual FBox GetBounds() const override;
	PCG_API virtual FBox GetStrictBounds() const override;
	PCG_API virtual FVector GetNormal() const override;
	PCG_API virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	PCG_API virtual bool HasNonTrivialTransform() const override;
	PCG_API virtual bool RequiresCollapseToSample() const override;
	PCG_API virtual void InitializeTargetMetadata(const FPCGInitializeFromDataParams& InParams, UPCGMetadata* MetadataToInitialize) const override;
protected:
	PCG_API virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	//~End UPCGSpatialData interface

public:
	//~Begin UPCGSpatialDataWithPointCache interface
	PCG_API virtual const UPCGPointData* CreatePointData(FPCGContext* Context) const override;
	PCG_API virtual const UPCGPointArrayData* CreatePointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	//~End UPCGSpatialDataWithPointCache interface

protected:
	PCG_API const UPCGBasePointData* CreateBasePointData(FPCGContext* Context, TSubclassOf<UPCGBasePointData> PointDataClass) const;

	PCG_API void CopyBaseProjectionClass(UPCGProjectionData* NewProjectionData) const;

	PCG_API FBox ProjectBounds(const FBox& InBounds) const;

	/** Applies data from target point to projected point, conditionally according to the projection params. */
	PCG_API void ApplyProjectionResult(const FPCGPoint& InTargetPoint, FPCGPoint& InOutProjected) const;

	PCG_API void GetIncludeExcludeAttributeNames(TSet<FName>& OutAttributeNames) const;

	PCG_API void SetupTargetMetadata(UPCGMetadata* MetadataToInitialize) const;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = SpatialData)
	TObjectPtr<const UPCGSpatialData> Source = nullptr;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = SpatialData)
	TObjectPtr<const UPCGSpatialData> Target = nullptr;

	UPROPERTY()
	FBox CachedBounds = FBox(EForceInit::ForceInit);

	UPROPERTY()
	FBox CachedStrictBounds = FBox(EForceInit::ForceInit);

	UPROPERTY(BlueprintReadwrite, VisibleAnywhere, Category = SpatialData)
	FPCGProjectionParams ProjectionParams;
};
