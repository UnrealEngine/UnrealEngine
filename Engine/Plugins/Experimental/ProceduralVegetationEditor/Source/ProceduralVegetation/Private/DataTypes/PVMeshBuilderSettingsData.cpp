// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVMeshBuilderSettingsData.h"

#include "PCGContext.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderMeshDetail, UPVMeshBuilderMeshDetailData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderProfileDetail,   UPVMeshBuilderProfileDetailData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderBranchRadius,    UPVMeshBuilderBranchRadiusData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderDisplacement,    UPVMeshBuilderDisplacementData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderSkeletonShaping, UPVMeshBuilderSkeletonShapingData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshBuilderMaterialDetail,  UPVMeshBuilderMaterialDetailData);
PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMeshLOD,                    UPVMeshLODData);

void UPVMeshLODData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (!bFullDataCrc)
	{
		AddUIDToCrc(Ar);
		return;
	}

	FString ClassName = StaticClass()->GetPathName();
	Ar << ClassName;

	int32 SkeletonResolution = Params.SkeletonResolution;
	Ar << SkeletonResolution;

	int32 NumLODs = Params.LODs.Num();
	Ar << NumLODs;

	for (const FPVMeshBuilderLODParams& LODParams : Params.LODs)
	{
		Ar << LODParams;
	}
}
