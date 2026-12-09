// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVData.h"

#include "PVImportedMeshData.generated.h"

// One imported LOD: skeleton in the primary collection, retained geometry as a SEPARATE mesh entry.
// Type-info is a hidden SIBLING of FPCGDataTypeInfo (not a Growth subtype): consumers opt in via SkeletonFamilyInput(), never is-a.
USTRUCT()
struct FPVDataTypeInfoImportedMesh : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

	// Mesh is a sibling, not a supertype, so wiring into a Mesh consumer needs this to auto-insert the converter.
	PROCEDURALVEGETATION_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override;

#if WITH_EDITOR
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class PROCEDURALVEGETATION_API UPVImportedMeshData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoImportedMesh)
	//~ End UPCGData interface

	// Mesh entry: retained geometry + per-vertex skin bind + bind-pose snapshot. IMMUTABLE and SHARED - to
	// change it, build a new collection and Set it; never mutate through the returned pointer.
	bool HasMesh() const { return Mesh.IsValid(); }
	const TSharedPtr<const FManagedArrayCollection>& GetMesh() const { return Mesh; }
	uint32 GetMeshCrc() const { return MeshCrc; }

	// Takes ownership of a freshly-built mesh collection, snapshots its CRC once, then stores it immutably.
	void SetMesh(FManagedArrayCollection&& InMesh);
	// Shares an already-immutable mesh with its precomputed CRC (no re-hash) - used to carry it forward unchanged.
	void SetSharedMesh(TSharedPtr<const FManagedArrayCollection> InMesh, uint32 InCrc);

	//~ Begin UPCGData interface
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	//~ End UPCGData interface

	//~ Begin UPVData interface
	virtual UPVData* CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const override;
	//~ End UPVData interface

private:
	TSharedPtr<const FManagedArrayCollection> Mesh;
	uint32 MeshCrc = 0;
};
