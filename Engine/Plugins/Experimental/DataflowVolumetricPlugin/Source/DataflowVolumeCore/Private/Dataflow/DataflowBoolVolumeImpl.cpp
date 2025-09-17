// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowBoolVolumeImpl.h"

namespace UE::DataflowVolume::Private
{
	/* --------------------------------------------------------------------------------------------------------------- */
	/* FDataflowBoolVolumeImpl */
	/* --------------------------------------------------------------------------------------------------------------- */
	void FDataflowBoolVolumeImpl::SetGrid(const openvdb::BoolGrid::Ptr& InBoolGrid, const FString& InGridName)
	{
		FDataflowVolumeImpl::SetGrid(InBoolGrid, InGridName);

		BoolGrid = InBoolGrid;
	}

	openvdb::BoolGrid::Ptr FDataflowBoolVolumeImpl::GetGrid() const
	{
		return BoolGrid;
	}

	FString FDataflowBoolVolumeImpl::GetGridType() const
	{
		if (BoolGrid)
		{
			std::string GridType = BoolGrid->gridType();
			return FString(GridType.c_str());
		}

		return {};
	}

	FString FDataflowBoolVolumeImpl::VolumeInfo() const
	{
		FString BaseString = FDataflowVolumeImpl::VolumeInfo();

		FString OutputStr;
		OutputStr.Appendf(TEXT("\n----------------------------------------\n"));
		OutputStr += BaseString;

		FString GridType = this->GetGridType();

		OutputStr.Appendf(TEXT("Type: %s\n"),
			*GridType);

		OutputStr.Appendf(TEXT("----------------------------------------\n"));

		return OutputStr;
	}

	void FDataflowBoolVolumeImpl::GetActiveVoxels(TArray<FBox>& OutActiveVoxels) const
	{
		if (BoolGrid)
		{
			const openvdb::Index64 ActiveVoxelCount = BoolGrid->activeVoxelCount();
			OutActiveVoxels.AddUninitialized(ActiveVoxelCount);

			openvdb::math::Transform T = this->BoolGrid->transform();

			int32 Idx = 0;
			for (openvdb::BoolGrid::ValueOnCIter iter = this->BoolGrid->cbeginValueOn(); iter.test(); ++iter)
			{
				if (iter.isVoxelValue())
				{
					openvdb::CoordBBox BBox;
					iter.getBoundingBox(BBox);

					const openvdb::Vec3d BBoxMin(BBox.min().x() - 0.5, BBox.min().y() - 0.5, BBox.min().z() - 0.5);
					const openvdb::Vec3d BBoxMax(BBox.max().x() + 0.5, BBox.max().y() + 0.5, BBox.max().z() + 0.5);

					const openvdb::Vec3d BBoxMinWS = BoolGrid->transform().indexToWorld(BBoxMin);
					const openvdb::Vec3d BBoxMaxWS = BoolGrid->transform().indexToWorld(BBoxMax);

					FVector Min(BBoxMinWS.x(), BBoxMinWS.y(), BBoxMinWS.z());
					FVector Max(BBoxMaxWS.x(), BBoxMaxWS.y(), BBoxMaxWS.z());

					OutActiveVoxels[Idx++] = FBox(Min, Max);
				}
			}
		}
	}
}

