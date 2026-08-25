// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVCommon.h"

#include "DataTypes/PVGrowthData.h"
#include "DataTypes/PVImportedMeshData.h"
#include "DataTypes/PVImportedMeshLODData.h"

namespace PV::Types
{
	FPCGDataTypeIdentifier SkeletonFamilyInput()
	{
		return FPCGDataTypeIdentifier::Construct(
			FPVDataTypeInfoGrowth::AsId(),
			FPVDataTypeInfoImportedMesh::AsId(),
			FPVDataTypeInfoImportedMeshLOD::AsId());
	}
}
