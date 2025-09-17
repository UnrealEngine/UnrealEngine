// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowVolumeImpl.h"
#include "Dataflow/OpenVDB.h"

namespace UE::DataflowVolume::Private
{
	/* --------------------------------------------------------------------------------------------------------------- */
	/* FDataflowBoolVolumeImpl */
	/* --------------------------------------------------------------------------------------------------------------- */
	class FDataflowBoolVolumeImpl : public FDataflowVolumeImpl
	{
	private:
		openvdb::BoolGrid::Ptr BoolGrid = nullptr;

	public:
		void SetGrid(const openvdb::BoolGrid::Ptr& InBoolGrid, const FString& InGridName = "");
		openvdb::BoolGrid::Ptr GetGrid() const;
		FString GetGridType() const;
		FString VolumeInfo() const;
		virtual void GetActiveVoxels(TArray<FBox>& OutActiveVoxels) const override;
	};
}



