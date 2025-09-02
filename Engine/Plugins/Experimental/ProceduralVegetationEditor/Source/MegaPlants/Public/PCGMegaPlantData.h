// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGSpatialData.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "PCGMegaPlantData.generated.h"

struct FPCGContext;

UENUM()
enum class EMegaPlantRenderType : uint8
{
	None 		= 0,
	Skeleton 	= 1 << 0,
	Mesh 		= 1 << 1,
	Foliage 	= 1 << 2,
	Bones 		= 1 << 3,

	// Add new renter type above
	Count	
};

ENUM_CLASS_FLAGS(EMegaPlantRenderType)

UCLASS(BlueprintType, ClassGroup = (Procedural))
class MEGAPLANTS_API UPCGMegaPlantData : public UPCGSpatialData
{
	GENERATED_BODY()

public:
	UPCGMegaPlantData(const FObjectInitializer& ObjectInitializer);
	
	void Initialize(FManagedArrayCollection&& InCollection, bool bCanTakeOwnership = false);
	
	// ~Begin UPCGData interface
	virtual EPCGDataType GetDataType() const override { return EPCGDataType::Other; }
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	// ~Begin UPCGSpatialData interface
	virtual int GetDimension() const override { return 3; }
	virtual FBox GetBounds() const override;
	virtual bool SamplePoint(const FTransform& Transform, const FBox& Bounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const override;
	//~End UPCGSpatialData interface

	const FManagedArrayCollection& GetCollection() const { return Collection; }

#if WITH_EDITOR
	const TArray<EMegaPlantRenderType>& GetRenderType() const { return RenderType; }
	void SetRenderType(TArray<EMegaPlantRenderType> InRenderType) const { RenderType = InRenderType; }
#endif
	
protected:

	FManagedArrayCollection Collection;

#if WITH_EDITOR
	mutable TArray<EMegaPlantRenderType> RenderType;
#endif
	
	// ~Begin UPCGData interface
	virtual bool SupportsFullDataCrc() const override { return true; }
	// ~End UPCGData interface

	// ~Begin UPCGSpatialData interface
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
public:
	virtual const UPCGPointData* ToPointData(FPCGContext* Context, const FBox& InBounds) const override;
	virtual const UPCGPointArrayData* ToPointArrayData(FPCGContext* Context, const FBox& InBounds) const override;
	//~End UPCGSpatialData interface
	
private:
	const UPCGBasePointData* ToBasePointData(FPCGContext* Context, const FBox& InBounds, TSubclassOf<UPCGBasePointData> PointDataClass) const;
protected:
	
	mutable FBox CachedBounds = FBox(EForceInit::ForceInit);
};
