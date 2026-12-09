// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataTypes/PVImportedMeshData.h"

#include "DataTypes/PVMeshData.h"
#include "Nodes/PVConvertImportedMeshToMeshDataSettings.h"

#include "PCGContext.h"
#include "Serialization/ArchiveCrc32.h"

PCG_DEFINE_TYPE_INFO(FPVDataTypeInfoImportedMesh, UPVImportedMeshData);

bool FPVDataTypeInfoImportedMesh::SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings, FText* OptionalOutCompatibilityMessage) const
{
	if (OutputType.IsSameType(FPVDataTypeInfoMesh::AsId()))
	{
		if (OptionalOutConversionSettings)
		{
			*OptionalOutConversionSettings = UPVConvertImportedMeshToMeshDataSettings::StaticClass();
		}

		return true;
	}

	return FPCGDataTypeInfo::SupportsConversionTo(ThisType, OutputType, OptionalOutConversionSettings, OptionalOutCompatibilityMessage);
}

void UPVImportedMeshData::SetMesh(FManagedArrayCollection&& InMesh)
{
	// Hash once, here, while we still hold a mutable collection (the shared mesh is const from here on).
	FArchiveCrc32 CrcArchive;
	CrcArchive << InMesh;
	MeshCrc = CrcArchive.GetCrc();

	Mesh = MakeShared<const FManagedArrayCollection>(MoveTemp(InMesh));
}

void UPVImportedMeshData::SetSharedMesh(TSharedPtr<const FManagedArrayCollection> InMesh, uint32 InCrc)
{
	Mesh = MoveTemp(InMesh);
	MeshCrc = InCrc;
}

void UPVImportedMeshData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	Super::AddToCrc(Ar, bFullDataCrc);

	if (bFullDataCrc)
	{
		FString ClassName = StaticClass()->GetPathName();
		Ar << ClassName;

		// The mesh entry lives outside the primary (skeleton) collection, so fold its identity in explicitly.
		bool bHasMesh = Mesh.IsValid();
		Ar << bHasMesh;

		uint32 LocalMeshCrc = MeshCrc;
		Ar << LocalMeshCrc;
	}
	else
	{
		AddUIDToCrc(Ar);
	}
}

UPVData* UPVImportedMeshData::CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const
{
	// Super builds the correct concrete type and copies the base payload; we add only the mesh entry.
	UPVData* NewData = Super::CloneWithCollection(Context, MoveTemp(InCollection));
	UPVImportedMeshData* NewMeshData = CastChecked<UPVImportedMeshData>(NewData);

	// Carry the immutable mesh entry forward unchanged (ref-count bump, no deep copy) with its CRC.
	NewMeshData->Mesh = Mesh;
	NewMeshData->MeshCrc = MeshCrc;

	return NewData;
}
