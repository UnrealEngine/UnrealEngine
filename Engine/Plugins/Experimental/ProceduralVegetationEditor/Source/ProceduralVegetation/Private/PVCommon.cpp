// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
