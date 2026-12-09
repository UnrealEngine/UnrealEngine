// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVData.h"

#include "PVImportedMeshLODData.generated.h"

// One imported LOD's retained geometry, tagged with the source-model LOD it came from. Held immutably
// and shared (edits never touch geometry, so entries are forwarded by ref-count bump down the chain).
struct FPVLODMeshEntry
{
	TSharedPtr<const FManagedArrayCollection> Mesh;
	uint32 MeshCrc = 0;
	int32 SourceLODIndex = 0;
};

// A multi-LOD imported plant: ONE shared skeleton (primary collection) plus N per-LOD mesh entries, so one
// skeleton edit deforms every LOD. Type-info is a hidden SIBLING of FPCGDataTypeInfo: consumers opt in via SkeletonFamilyInput(), not is-a.
USTRUCT()
struct FPVDataTypeInfoImportedMeshLOD : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

	// Leaves OptionalOutConversionSettings unset: reaching Mesh takes two nodes, which one class cannot express.
	PROCEDURALVEGETATION_API virtual bool SupportsConversionTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, TSubclassOf<UPCGSettings>* OptionalOutConversionSettings = nullptr, FText* OptionalOutCompatibilityMessage = nullptr) const override;

	// Spawns Split Imported Mesh LODs -> Convert Import Mesh To PV Mesh Data; the inherited one-node version cannot.
	PROCEDURALVEGETATION_API virtual TOptional<TArray<UPCGNode*>> AddConversionNodesTo(const FPCGDataTypeIdentifier& ThisType, const FPCGDataTypeIdentifier& OutputType, UPCGGraph* InGraph, UPCGPin* InUpstreamPin, UPCGPin* InDownstreamPin) const override;

#if WITH_EDITOR
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class PROCEDURALVEGETATION_API UPVImportedMeshLODData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoImportedMeshLOD)
	//~ End UPCGData interface

	// Per-LOD mesh entries; the skeleton they all share lives in the primary collection.
	int32 GetNumLODs() const { return LODMeshes.Num(); }
	bool HasLODs() const { return LODMeshes.Num() > 0; }
	const TArray<FPVLODMeshEntry>& GetLODEntries() const { return LODMeshes; }

	// Null when InLODIndex is out of range - nullable by design so a caller cannot skip the bounds
	// check that TArray::operator[] compiles out in Shipping.
	const FPVLODMeshEntry* FindLODEntry(int32 InLODIndex) const
	{
		return LODMeshes.IsValidIndex(InLODIndex) ? &LODMeshes[InLODIndex] : nullptr;
	}

	// Takes ownership of a freshly-built LOD mesh, snapshots its CRC once, then stores it immutably.
	void AddLODMesh(FManagedArrayCollection&& InMesh, int32 InSourceLODIndex);
	// Appends an already-immutable LOD mesh with its precomputed CRC (no re-hash).
	void AddSharedLODMesh(TSharedPtr<const FManagedArrayCollection> InMesh, uint32 InCrc, int32 InSourceLODIndex);

	//~ Begin UPCGData interface
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	//~ End UPCGData interface

	//~ Begin UPVData interface
	virtual UPVData* CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const override;
	//~ End UPVData interface

private:
	TArray<FPVLODMeshEntry> LODMeshes;
};
