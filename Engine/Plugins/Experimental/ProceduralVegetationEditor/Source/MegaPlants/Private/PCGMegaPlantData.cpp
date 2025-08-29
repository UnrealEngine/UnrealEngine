// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantData.h"
#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Helpers/PCGHelpers.h"
#include "Serialization/ArchiveCrc32.h"
#include "UObject/Package.h"

UPCGMegaPlantData::UPCGMegaPlantData(const FObjectInitializer& ObjectInitializer)
	: UPCGSpatialData(ObjectInitializer)
{
	
}

void UPCGMegaPlantData::Initialize(FManagedArrayCollection&& InCollection, bool bCanTakeOwnership)
{
	Collection = InCollection;
}

void UPCGMegaPlantData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		// Implementation note: metadata not supported at this point.

		FString ClassName = StaticClass()->GetPathName();

		Ar << ClassName;
		Ar << Collection;
#if WITH_EDITOR
		Ar << RenderType;
#endif
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

FBox UPCGMegaPlantData::GetBounds() const
{
	return CachedBounds;
}

bool UPCGMegaPlantData::SamplePoint(const FTransform& InTransform, const FBox& InBounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	return false;
}

const UPCGBasePointData* UPCGMegaPlantData::ToBasePointData(FPCGContext* Context, const FBox& InBounds, TSubclassOf<UPCGBasePointData> PointDataClass) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGPrimitiveData::CreatePointData);

	UPCGBasePointData* Data = FPCGContext::NewObject_AnyThread<UPCGBasePointData>(Context, GetTransientPackage(), PointDataClass);
	return Data;
}

UPCGSpatialData* UPCGMegaPlantData::CopyInternal(FPCGContext* Context) const
{
	UPCGMegaPlantData* NewMegaPlantData = FPCGContext::NewObject_AnyThread<UPCGMegaPlantData>(Context);

	FManagedArrayCollection NewCollection;
	Collection.CopyTo(&NewCollection);
	
	NewMegaPlantData->Initialize(MoveTemp(NewCollection), /*bCanTakeOwnership=*/false);

#if WITH_EDITOR
	NewMegaPlantData->RenderType = RenderType;
#endif
	
	return NewMegaPlantData;
}

const UPCGPointArrayData* UPCGMegaPlantData::ToPointArrayData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointArrayData>(ToBasePointData(Context, InBounds, UPCGPointArrayData::StaticClass()));
}
const UPCGPointData* UPCGMegaPlantData::ToPointData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointData>(ToBasePointData(Context, InBounds, UPCGPointData::StaticClass()));
}

