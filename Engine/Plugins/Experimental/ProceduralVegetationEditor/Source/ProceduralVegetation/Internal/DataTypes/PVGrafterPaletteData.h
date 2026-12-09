// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PVData.h"
#include "PVGrowthData.h"
#include "PVGrafterPaletteData.generated.h"

USTRUCT()
struct FPVDataTypeInfoGrafterPalette : public FPCGDataTypeInfo
{
	GENERATED_BODY()

	PCG_DECLARE_TYPE_INFO(PROCEDURALVEGETATION_API);

#if WITH_EDITOR
	// If the type should be hidden to the user.
	virtual bool Hidden() const override { return true; };
#endif // WITH_EDITOR
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrafterPaletteData : public UPVData
{
	GENERATED_BODY()

public:
	//~ Begin UPCGData interface
	PCG_ASSIGN_DEFAULT_TYPE_INFO(FPVDataTypeInfoGrafterPalette)
	//~ End UPCGData interface

	// Palette entries are stored as the base UPVData so a graft can be a bare skeleton (UPVGrowthData) or an
	// imported mesh (UPVImportedMeshData / UPVImportedMeshLODData) that carries its geometry through to the Distributor.
	void Initialize(TArray<TObjectPtr<UPVData>>&& InGrowthDataElements);
	// Prevent callers from using the base initializer, which would leave GrowthDataElements unpopulated.
	void Initialize(FManagedArrayCollection&&) = delete;

	// ~Begin UPCGData interface
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
	// ~End UPCGData interface

	const TArray<TObjectPtr<UPVData>>& GetGrowthDataElements() const { return GrowthDataElements; }
	TArray<TObjectPtr<UPVData>>& GetGrowthDataElements() { return GrowthDataElements; }
	
protected:
	// ~Begin UPCGData interface
	virtual bool SupportsFullDataCrc() const override { return true; }
	// ~End UPCGData interface

	// ~Begin UPVData interface
	virtual UPVData* CloneWithCollection(FPCGContext* Context, FManagedArrayCollection&& InCollection) const override;
	// ~End UPVData interface
	
	UPROPERTY()
	TArray<TObjectPtr<UPVData>> GrowthDataElements;
};