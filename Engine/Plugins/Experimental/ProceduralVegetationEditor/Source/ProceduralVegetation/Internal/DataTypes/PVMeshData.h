// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVData.h"

#include "DataTypes/PVLODData.h"

#include "PVMeshData.generated.h"

USTRUCT()
struct FPVDataTypeInfoMesh : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override
	{
		return true;
	}
#endif // WITH_EDITOR
};

/**
 * Mesh output of the procedural vegetation graph: one FPVLODData per level of detail.
 *
 * Any call that changes NumLODs() invalidates references into the LOD array. ReserveLODs() up front to keep
 * them stable.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class PROCEDURALVEGETATION_API UPVMeshData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoMesh)
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	//~ End UPCGData interface

	void InitializeLODs(TArray<FPVLODData>&& InLODs);

	void ReserveLODs(int32 InNumLODs);

	int32 NumLODs() const;

	bool IsValidLODIndex(int32 InLODIndex) const;

	const FPVLODData& GetLOD(int32 InLODIndex) const;

	/**
	 * @return The LOD at the given index for writing, copying both its skeleton and its mesh if shared. The index
	 *         must be valid. Prefer GetMutableLODSkeleton() or GetMutableLODMesh() when only one is written.
	 */
	FPVLODData& GetMutableLOD(int32 InLODIndex);

	TArrayView<FPVLODData> GetMutableLODs();

	/**
	 * @return The given LOD's skeleton for writing, copying it if shared. The index must be valid. Call
	 *         FPVLODData::InvalidateMesh() if the points change.
	 */
	FManagedArrayCollection& GetMutableLODSkeleton(int32 InLODIndex);

	UE::Geometry::FDynamicMesh3& GetMutableLODMesh(int32 InLODIndex);

	TArrayView<FPVLODData> GetLODsWithMutableSkeletons();

	const TArray<FPVLODData>& GetLODs() const;

	int32 AddLOD(FPVLODData&& InLOD);

	int32 AddLODCopy(const FPVLODData& InLOD);

protected:
	//~ Begin UPVData interface
	virtual UPVData* CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const override;
	//~ End UPVData interface

private:
	TArray<FPVLODData> LODs;
};
