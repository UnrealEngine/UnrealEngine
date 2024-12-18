// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSpatialData.h"

#include "Utils/PCGPointOctree.h"

#include "PCGBasePointData.generated.h"


UCLASS(Abstract)
class PCG_API UPCGBasePointData : public UPCGSpatialData
{
	GENERATED_BODY()

public:
	UPCGBasePointData(const FObjectInitializer& ObjectInitializer);
	
	virtual bool IsValidRef(const PCGPointOctree::FPointRef& InPointRef) const PURE_VIRTUAL(UPCGBasePointData::IsValidRef, return false;);

	virtual bool IsPointOctreeDirty() const PURE_VIRTUAL(UPCGBasePointData::IsPointOctreeDirty, return false;);
	virtual const PCGPointOctree::FPointOctree& GetPointOctree() const PURE_VIRTUAL(UPCGBasePointData::GetPointOctree, static PCGPointOctree::FPointOctree Empty; return Empty;);

	virtual int32 GetNumPoints() const PURE_VIRTUAL(UPCGBasePointData::GetNumPoints, return 0;);

	virtual TArray<FTransform> GetTransformsCopy() const PURE_VIRTUAL(UPCGBasePointData::GetTransforms, return TArray<FTransform>(););
	
	virtual const FTransform& GetTransform(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetTransform, return FTransform::Identity;);
	virtual float GetDensity(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetDensity, return 0.f;);
	virtual const FVector& GetBoundsMin(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetBoundsMin, return FVector::ZeroVector;);
	virtual const FVector& GetBoundsMax(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetBoundsMin, return FVector::ZeroVector;);
	virtual const FVector4& GetColor(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetColor, static FVector4 Zero(0.0f); return Zero;);
	virtual float GetSteepness(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetSteepness, return 0.f;);
	virtual int32 GetSeed(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetSeed, return 0;);
	virtual int64 GetMetadataEntry(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetMetadataEntry, return 0;);

	virtual FBoxSphereBounds GetDensityBounds(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetDensityBounds, return FBoxSphereBounds(););
	virtual FBox GetLocalDensityBounds(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetLocalDensityBounds, return FBox(););
	virtual FBox GetLocalBounds(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetLocalBounds, return FBox(););
	virtual FVector GetLocalCenter(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetLocalCenter, return FVector::ZeroVector;);
	virtual FVector GetExtents(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetExtents, return FVector::ZeroVector;);
	virtual FVector GetScaledExtents(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetScaledExtents, return FVector::ZeroVector;);
	virtual FVector GetLocalSize(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetLocalSize, return FVector::ZeroVector;);
	virtual FVector GetScaledLocalSize(int32 InPointIndex) const PURE_VIRTUAL(UPCGBasePointData::GetScaledLocalSize, return FVector::ZeroVector;);

	/** Metadata specific */
	virtual FPCGMetadataLayerID GetDefaultMetadataLayerID() const override { return PCGMetadataLayerID::Elements; }
	virtual TArray<FPCGMetadataLayerID> GetAllSupportedMetadataLayerIDs() const override { return {PCGMetadataLayerID::Data, PCGMetadataLayerID::Elements}; }
};