// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataTypes/PVLODData.h"

#include "GeometryCollection/ManagedArrayCollection.h"

#include "Nodes/PVExportSettings.h"

#include "PVExportEntry.generated.h"

class UPCGNode;

/** Counters for one level of detail an export entry will write. INDEX_NONE marks a counter that could not be read. */
USTRUCT()
struct FPVOutputLODStats
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category="Stats")
	int32 LODIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category="Stats", DisplayName="Num Vertices (Trunk)", meta=(EditCondition="NumVertices != -1"))
	int32 NumVertices = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", DisplayName="Num Triangles (Trunk)", meta=(EditCondition="NumTris != -1"))
	int32 NumTris = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="NumFoliage != -1"))
	int32 NumFoliage = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="NumFoliageInstances != -1"))
	int32 NumFoliageInstances = -1;
};

USTRUCT()
struct FPVOutputEntryStats
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="NumPoints != -1"))
	int32 NumPoints = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="NumBranches != -1"))
	int32 NumBranches = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="NumBones != -1"))
	int32 NumBones = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(Tooltip="One entry per LOD the export will write, LOD 0 first."))
	TArray<FPVOutputLODStats> LODStats;

	UPROPERTY(VisibleAnywhere, Category="Stats", DisplayName="Total Num Vertices (Trunk)", meta=(EditCondition="TotalNumVertices != -1",
		Tooltip="Trunk vertices across the whole LOD chain."))
	int32 TotalNumVertices = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", DisplayName="Total Num Triangles (Trunk)", meta=(EditCondition="TotalNumTris != -1",
		Tooltip="Trunk triangles across the whole LOD chain."))
	int32 TotalNumTris = -1;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(EditCondition="TotalNumFoliageInstances != -1",
		Tooltip="Placed foliage instances across the whole LOD chain."))
	int32 TotalNumFoliageInstances = -1;

	void SetupStats(const FManagedArrayCollection& InOriginalSkeleton, TConstArrayView<FPVLODData> InLODs);
};

UCLASS()
class PROCEDURALVEGETATION_API UPVExportEntry : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	bool bExport = true;

	UPROPERTY(Transient)
	bool bIsNodeSelected = false;

	UPROPERTY(Transient)
	TObjectPtr<UPCGNode> Node = nullptr;

	UPROPERTY(VisibleAnywhere, Category="Stats", DisplayName="Has Foliage")
	bool bExportFoliage = true;

	UPROPERTY(VisibleAnywhere, Category="Stats", meta=(ShowOnlyInnerProperties))
	FPVOutputEntryStats Stats;

	UPROPERTY(EditAnywhere, Category="Export Settings", meta=(ShowOnlyInnerProperties))
	TObjectPtr<UPVExportSettings> Settings = nullptr;

	TSharedPtr<FManagedArrayCollection> OutputCollection;

	TArray<FPVLODData> LODs;

	void Initialize(
		const TSharedPtr<FManagedArrayCollection>& InCollection,
		const TObjectPtr<UPCGNode> InNode,
		bool InIsNodeSelected,
		bool InHasFoliage,
		TConstArrayView<FPVLODData> InLODs
	);
};
