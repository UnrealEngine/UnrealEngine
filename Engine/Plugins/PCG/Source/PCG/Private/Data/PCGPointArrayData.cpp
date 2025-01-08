// Copyright Epic Games, Inc. All Rights Reserved.

#include "Data/PCGPointArrayData.h"

#include "PCGContext.h"

#include "Data/PCGPointData.h"

void UPCGPointArrayData::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);

	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(PointArray.GetSizeBytes());
}

const UPCGPointData* UPCGPointArrayData::ToPointData(FPCGContext* Context, const FBox& InBounds) const
{
	UPCGPointData* PointData = FPCGContext::NewObject_AnyThread<UPCGPointData>(Context);
	PointData->InitializeFromData(this);

	CopyPoints(this, PointData, {}, /*bCopyAll=*/true);

	return PointData;
}

UPCGSpatialData* UPCGPointArrayData::CopyInternal(FPCGContext* Context) const
{
	UPCGPointArrayData* NewPointData = FPCGContext::NewObject_AnyThread<UPCGPointArrayData>(Context);
	
	NewPointData->PointArray = PointArray;

	return NewPointData;
}

void UPCGPointArrayData::CopyPointsTo(UPCGBasePointData* OutData, int32 ReadStartIndex, int32 WriteStartIndex, int32 Count) const
{
	if (UPCGPointArrayData* PointArrayData = Cast<UPCGPointArrayData>(OutData))
	{
		PointArray.CopyPointsTo(PointArrayData->PointArray, ReadStartIndex, WriteStartIndex, Count);
	}
	else
	{
		Super::CopyPointsTo(OutData, ReadStartIndex, WriteStartIndex, Count);
	}
}