// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVFoliagePaletteMeshData.h"

#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoFoliagePaletteMesh, UPVFoliagePaletteMeshData);

void UPVFoliagePaletteMeshData::Initialize(const FSoftObjectPath& InMeshPath, EPVFoliagePaletteMeshBakeState InBakeState, uint32 InParamsHash)
{
	MeshPath = InMeshPath;
	BakeState = InBakeState;
	ParamsHash = InParamsHash;
}

void UPVFoliagePaletteMeshData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		FString ClassName = StaticClass()->GetPathName();
		FString MeshPathString = MeshPath.ToString();
		uint8 BakeStateValue = static_cast<uint8>(BakeState);
		uint32 ParamsHashValue = ParamsHash;

		Ar << ClassName;
		Ar << MeshPathString;
		Ar << BakeStateValue;
		Ar << ParamsHashValue;
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

// UPVData::CopyInternal allocates a UPVData and copies only Collection, so it would lose both the derived
// type and the payload.
UPCGSpatialData* UPVFoliagePaletteMeshData::CopyInternal(FPCGContext* Context) const
{
	UPVFoliagePaletteMeshData* NewData = FPCGContext::NewObject_AnyThread<UPVFoliagePaletteMeshData>(Context);
	NewData->Initialize(MeshPath, BakeState, ParamsHash);

	return NewData;
}
