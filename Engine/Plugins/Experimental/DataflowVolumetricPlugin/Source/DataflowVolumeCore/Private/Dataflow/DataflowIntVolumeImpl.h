// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowVolumeImpl.h"
#include "Dataflow/OpenVDB.h"

namespace UE::DataflowVolume::Private
{
	/* --------------------------------------------------------------------------------------------------------------- */
	/* FDataflowIntVolumeImpl */
	/* --------------------------------------------------------------------------------------------------------------- */

	class FDataflowIntVolumeImpl : public FDataflowVolumeImpl
	{
	private:
		openvdb::Int32Grid::Ptr IntGrid = nullptr;

	public:
		void SetGrid(const openvdb::Int32Grid::Ptr& InIntGrid, const FString& InGridName = "");

		openvdb::Int32Grid::Ptr GetGrid() const;

		FString GetGridType() const;

		virtual FString VolumeInfo() const override;

		void VolumeSample(const TArray<FVector>& InPoints, TArray<int32>& OutValues) const;

		virtual void GetActiveVoxels(TArray<FBox>& OutActiveVoxels) const override;
	};
}
