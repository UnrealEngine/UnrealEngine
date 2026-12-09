// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVMeshData.h"

#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoMesh, UPVMeshData);

void UPVMeshData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (!bFullDataCrc)
	{
		return;
	}

	int32 NumLODsToHash = LODs.Num();
	Ar << NumLODsToHash;

	for (const FPVLODData& LOD : LODs)
	{
		LOD.AddToCrc(Ar);
	}
}

void UPVMeshData::InitializeLODs(TArray<FPVLODData>&& InLODs)
{
	LODs = MoveTemp(InLODs);
}

void UPVMeshData::ReserveLODs(int32 InNumLODs)
{
	LODs.Reserve(InNumLODs);
}

int32 UPVMeshData::NumLODs() const
{
	return LODs.Num();
}

bool UPVMeshData::IsValidLODIndex(int32 InLODIndex) const
{
	return LODs.IsValidIndex(InLODIndex);
}

const FPVLODData& UPVMeshData::GetLOD(int32 InLODIndex) const
{
	check(LODs.IsValidIndex(InLODIndex));
	return LODs[InLODIndex];
}

FPVLODData& UPVMeshData::GetMutableLOD(int32 InLODIndex)
{
	check(LODs.IsValidIndex(InLODIndex));

	FPVLODData& LOD = LODs[InLODIndex];
	LOD.UnshareSkeleton();
	LOD.UnshareMesh();

	return LOD;
}

TArrayView<FPVLODData> UPVMeshData::GetMutableLODs()
{
	for (FPVLODData& LOD : LODs)
	{
		LOD.UnshareSkeleton();
		LOD.UnshareMesh();
	}

	return LODs;
}

FManagedArrayCollection& UPVMeshData::GetMutableLODSkeleton(int32 InLODIndex)
{
	check(LODs.IsValidIndex(InLODIndex));
	return LODs[InLODIndex].GetMutableSkeletonCollection();
}

UE::Geometry::FDynamicMesh3& UPVMeshData::GetMutableLODMesh(int32 InLODIndex)
{
	check(LODs.IsValidIndex(InLODIndex));
	return LODs[InLODIndex].GetMutableMesh();
}

TArrayView<FPVLODData> UPVMeshData::GetLODsWithMutableSkeletons()
{
	for (FPVLODData& LOD : LODs)
	{
		LOD.UnshareSkeleton();
	}

	return LODs;
}

const TArray<FPVLODData>& UPVMeshData::GetLODs() const
{
	return LODs;
}

int32 UPVMeshData::AddLOD(FPVLODData&& InLOD)
{
	return LODs.Add(MoveTemp(InLOD));
}

int32 UPVMeshData::AddLODCopy(const FPVLODData& InLOD)
{
	return LODs.Add(InLOD.DeepCopy());
}

UPVData* UPVMeshData::CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const
{
	UPVData* NewData = Super::CloneWithCollection(Context, MoveTemp(InCollection));

	CastChecked<UPVMeshData>(NewData)->LODs = LODs;

	return NewData;
}
