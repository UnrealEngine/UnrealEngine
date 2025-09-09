// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVPCGData.h"
#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Helpers/PCGHelpers.h"
#include "Serialization/ArchiveCrc32.h"
#include "UObject/Package.h"

UPVPCGData::UPVPCGData(const FObjectInitializer& ObjectInitializer)
	: UPCGSpatialData(ObjectInitializer)
{
	
}

void UPVPCGData::Initialize(FManagedArrayCollection&& InCollection, bool bCanTakeOwnership)
{
	Collection = InCollection;
}

void UPVPCGData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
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

#if PV_SHOW_DEBUG_VISUALIZATION 
		Ar << DebugSettings;
#endif
		
#endif
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

FBox UPVPCGData::GetBounds() const
{
	return CachedBounds;
}

bool UPVPCGData::SamplePoint(const FTransform& InTransform, const FBox& InBounds, FPCGPoint& OutPoint, UPCGMetadata* OutMetadata) const
{
	return false;
}

const UPCGBasePointData* UPVPCGData::ToBasePointData(FPCGContext* Context, const FBox& InBounds, TSubclassOf<UPCGBasePointData> PointDataClass) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGPrimitiveData::CreatePointData);

	UPCGBasePointData* Data = FPCGContext::NewObject_AnyThread<UPCGBasePointData>(Context, GetTransientPackage(), PointDataClass);
	return Data;
}

UPCGSpatialData* UPVPCGData::CopyInternal(FPCGContext* Context) const
{
	UPVPCGData* NewProceduralVegetationData = FPCGContext::NewObject_AnyThread<UPVPCGData>(Context);

	FManagedArrayCollection NewCollection;
	Collection.CopyTo(&NewCollection);
	
	NewProceduralVegetationData->Initialize(MoveTemp(NewCollection), /*bCanTakeOwnership=*/false);

#if WITH_EDITOR
	NewProceduralVegetationData->RenderType = RenderType;

#if PV_SHOW_DEBUG_VISUALIZATION 
	NewProceduralVegetationData->DebugSettings = DebugSettings;
#endif
	
#endif
	
	return NewProceduralVegetationData;
}

const UPCGPointArrayData* UPVPCGData::ToPointArrayData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointArrayData>(ToBasePointData(Context, InBounds, UPCGPointArrayData::StaticClass()));
}
const UPCGPointData* UPVPCGData::ToPointData(FPCGContext* Context, const FBox& InBounds) const
{
	return CastChecked<UPCGPointData>(ToBasePointData(Context, InBounds, UPCGPointData::StaticClass()));
}

