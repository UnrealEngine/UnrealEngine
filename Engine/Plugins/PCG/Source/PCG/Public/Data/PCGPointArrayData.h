// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGBasePointData.h"
#include "PCGPointArray.h"

#include "PCGPointArrayData.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class PCG_API UPCGPointArrayData : public UPCGBasePointData
{
	GENERATED_BODY()
public:	
	//~Begin UObject Interface
	virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;
	//~End UObject Interface

	virtual const UPCGPointData* ToPointData(FPCGContext* Context, const FBox& InBounds = FBox(EForceInit::ForceInit)) const override;
	virtual const UPCGPointArrayData* ToPointArrayData(FPCGContext* Context) const override { return this; }
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	virtual void CopyPointsTo(UPCGBasePointData* OutData, int32 ReadStartIndex, int32 WriteStartIndex, int32 Count) const;
	virtual EPCGPointNativeProperties GetAllocatedProperties() const override { return PointArray.GetAllocatedProperties(); }

	//~Begin UPCGBasePointData Interface
	virtual bool IsValidRef(const PCGPointOctree::FPointRef& InPointRef) const override { return InPointRef.Index >= 0 && InPointRef.Index < GetNumPoints(); }
	
	virtual int32 GetNumPoints() const override { return PointArray.GetNumPoints(); }
	virtual void SetNumPoints(int32 InNumPoints) override { PointArray.SetNumPoints(InNumPoints); }
		
	virtual void AllocateProperties(EPCGPointNativeProperties Properties) override { PointArray.Allocate(Properties); }
	virtual void FreeProperties(EPCGPointNativeProperties Properties) override { PointArray.Free(Properties); }
	virtual void MoveRange(int32 RangeStartIndex, int32 MoveToIndex, int32 NumElements) override { PointArray.MoveRange(RangeStartIndex, MoveToIndex, NumElements); }

	virtual TArray<FTransform> GetTransformsCopy() const { return PointArray.GetTransformCopy(); }

	virtual TPCGValueRange<FTransform> GetTransformValueRange(bool bAllocate = true) override { return PointArray.GetTransformValueRange(bAllocate); }
	virtual TPCGValueRange<float> GetDensityValueRange(bool bAllocate = true) override { return PointArray.GetDensityValueRange(bAllocate); }
	virtual TPCGValueRange<FVector> GetBoundsMinValueRange(bool bAllocate = true) override { return PointArray.GetBoundsMinValueRange(bAllocate); }
	virtual TPCGValueRange<FVector> GetBoundsMaxValueRange(bool bAllocate = true) override { return PointArray.GetBoundsMaxValueRange(bAllocate); }
	virtual TPCGValueRange<FVector4> GetColorValueRange(bool bAllocate = true) override { return PointArray.GetColorValueRange(bAllocate); }
	virtual TPCGValueRange<float> GetSteepnessValueRange(bool bAllocate = true) override { return PointArray.GetSteepnessValueRange(bAllocate); }
	virtual TPCGValueRange<int32> GetSeedValueRange(bool bAllocate = true) override { return PointArray.GetSeedValueRange(bAllocate); }
	virtual TPCGValueRange<int64> GetMetadataEntryValueRange(bool bAllocate = true) override { return PointArray.GetMetadataEntryValueRange(bAllocate); }

	virtual TConstPCGValueRange<FTransform> GetConstTransformValueRange() const override { return PointArray.GetConstTransformValueRange(); }
	virtual TConstPCGValueRange<float> GetConstDensityValueRange() const override { return PointArray.GetConstDensityValueRange(); }
	virtual TConstPCGValueRange<FVector> GetConstBoundsMinValueRange() const override { return PointArray.GetConstBoundsMinValueRange(); }
	virtual TConstPCGValueRange<FVector> GetConstBoundsMaxValueRange() const override { return PointArray.GetConstBoundsMaxValueRange(); }
	virtual TConstPCGValueRange<FVector4> GetConstColorValueRange() const override { return PointArray.GetConstColorValueRange(); }
	virtual TConstPCGValueRange<float> GetConstSteepnessValueRange() const override { return PointArray.GetConstSteepnessValueRange(); }
	virtual TConstPCGValueRange<int32> GetConstSeedValueRange() const override { return PointArray.GetConstSeedValueRange(); }
	virtual TConstPCGValueRange<int64> GetConstMetadataEntryValueRange() const override { return PointArray.GetConstMetadataEntryValueRange(); }
	//~End UPCGBasePointData Interface
		
private:

	UPROPERTY()
	FPCGPointArray PointArray;
};