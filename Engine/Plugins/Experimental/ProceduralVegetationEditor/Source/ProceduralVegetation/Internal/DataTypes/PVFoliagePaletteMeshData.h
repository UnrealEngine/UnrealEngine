// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVData.h"

#include "UObject/SoftObjectPath.h"

#include "PVFoliagePaletteMeshData.generated.h"

UENUM()
enum class EPVFoliagePaletteMeshBakeState : uint8
{
	// Mesh lives in an unsaved package and is only valid for the current editor session.
	Transient,
	// Mesh has been written to a saved asset, so cooked content can reference it.
	Baked
};

USTRUCT()
struct FPVDataTypeInfoFoliagePaletteMesh : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

/**
 * A generated mesh offered to a Foliage Palette entry in place of an authored asset.
 *
 * Carries only what cannot be recovered from the mesh itself. Materials, bounds and triangle counts are
 * deliberately absent: consumers resolve MeshPath and ask the mesh, so the two can never disagree.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVFoliagePaletteMeshData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoFoliagePaletteMesh)
	//~ End UPCGData interface

	void Initialize(const FSoftObjectPath& InMeshPath, EPVFoliagePaletteMeshBakeState InBakeState, uint32 InParamsHash);
	// Prevent callers from using the base initializer, which would leave the payload unpopulated.
	void Initialize(FManagedArrayCollection&&) = delete;

	// ~Begin UPCGData interface
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	const FSoftObjectPath& GetMeshPath() const { return MeshPath; }

	EPVFoliagePaletteMeshBakeState GetBakeState() const { return BakeState; }

	/**
	 * Digest of the generator parameters that produced the mesh.
	 *
	 * Two generations written to the same transient path differ only by this value, so it is what lets
	 * consumers tell them apart for staleness detection and for cache discrimination.
	 */
	uint32 GetParamsHash() const { return ParamsHash; }

protected:
	// ~Begin UPCGData interface
	virtual bool SupportsFullDataCrc() const override { return true; }
	// ~End UPCGData interface

	// ~Begin UPCGSpatialData interface
	virtual UPCGSpatialData* CopyInternal(FPCGContext* Context) const override;
	// ~End UPCGSpatialData interface

	UPROPERTY()
	FSoftObjectPath MeshPath;

	UPROPERTY()
	EPVFoliagePaletteMeshBakeState BakeState = EPVFoliagePaletteMeshBakeState::Transient;

	UPROPERTY()
	uint32 ParamsHash = 0;
};
