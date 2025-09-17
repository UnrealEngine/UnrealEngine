// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowVolume.h"
#include "Dataflow/DataflowVolumeImpl.h"

/* --------------------------------------------------------------------------------------------------------------- */
/* FDataflowVolume Implementation */
/* --------------------------------------------------------------------------------------------------------------- */

FDataflowVolume::FDataflowVolume(TSharedPtr<UE::DataflowVolume::Private::FDataflowVolumeImpl> InVolume, const FName InType)
	: Volume(InVolume)
	, Type(InType)
{}

FString FDataflowVolume::VolumeInfo() const
{
	if (Volume)
	{
		return Volume->VolumeInfo();
	}

	return {};
}

void FDataflowVolume::GetActiveVoxels(TArray<FBox>& OutActiveVoxels) const
{
	if (Volume)
	{
		Volume->GetActiveVoxels(OutActiveVoxels);
	}
}



