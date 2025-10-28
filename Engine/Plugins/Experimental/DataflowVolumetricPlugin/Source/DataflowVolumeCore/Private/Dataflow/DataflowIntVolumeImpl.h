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
		// Virtual functions
		virtual FString VolumeInfo() const override;
		virtual void GetActiveVoxels(TArray<FBox>& OutActiveVoxels) const override;
		virtual FBox GetVolumeBoundingBox() const override;
		virtual bool CreateVolumeTexture(UVolumeTexture* InVolumeTexture) const override;

		openvdb::Int32Grid::Ptr GetGrid() const;

		void SetGrid(const openvdb::Int32Grid::Ptr& InIntGrid, const FString& InGridName = "");

		FString GetGridType() const;

		void VolumeSample(const TArray<FVector>& InPoints, TArray<int32>& OutValues) const;

	};
}
