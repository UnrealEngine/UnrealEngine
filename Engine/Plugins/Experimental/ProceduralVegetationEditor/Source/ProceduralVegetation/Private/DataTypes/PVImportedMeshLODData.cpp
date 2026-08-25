// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataTypes/PVImportedMeshLODData.h"

#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoImportedMeshLOD, UPVImportedMeshLODData);

void UPVImportedMeshLODData::AddLODMesh(FManagedArrayCollection&& InMesh, int32 InSourceLODIndex)
{
	// Hash once, here, while we still hold a mutable collection (the shared mesh is const from here on).
	FArchiveCrc32 CrcArchive;
	CrcArchive << InMesh;

	FPVLODMeshEntry& Entry = LODMeshes.Emplace_GetRef();
	Entry.MeshCrc = CrcArchive.GetCrc();
	Entry.Mesh = MakeShared<const FManagedArrayCollection>(MoveTemp(InMesh));
	Entry.SourceLODIndex = InSourceLODIndex;
}

void UPVImportedMeshLODData::AddSharedLODMesh(TSharedPtr<const FManagedArrayCollection> InMesh, uint32 InCrc, int32 InSourceLODIndex)
{
	FPVLODMeshEntry& Entry = LODMeshes.Emplace_GetRef();
	Entry.Mesh = MoveTemp(InMesh);
	Entry.MeshCrc = InCrc;
	Entry.SourceLODIndex = InSourceLODIndex;
}

void UPVImportedMeshLODData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		FString ClassName = StaticClass()->GetPathName();
		Ar << ClassName;

		// The mesh entries live outside the primary (skeleton) collection, so fold their identity in explicitly.
		int32 NumEntries = LODMeshes.Num();
		Ar << NumEntries;
		for (const FPVLODMeshEntry& Entry : LODMeshes)
		{
			uint32 LocalMeshCrc = Entry.MeshCrc;
			int32 LocalLODIndex = Entry.SourceLODIndex;
			Ar << LocalMeshCrc;
			Ar << LocalLODIndex;
		}
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

UPVData* UPVImportedMeshLODData::CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const
{
	// Super builds the correct concrete type and copies the base payload; we add only the LOD entries.
	UPVData* NewData = Super::CloneWithCollection(Context, MoveTemp(InCollection));
	UPVImportedMeshLODData* NewLODData = CastChecked<UPVImportedMeshLODData>(NewData);

	// Carry all immutable per-LOD mesh entries forward unchanged (ref-count bump, no deep copy).
	NewLODData->LODMeshes = LODMeshes;

	return NewData;
}
