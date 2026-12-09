// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"

#include "PVSplitImportedMeshLODSettings.generated.h"

// Unbundles a multi-LOD ImportedMeshLOD into single-LOD ImportedMesh outputs, routing each LOD entry to the
// "LOD k" pin matching its SourceLODIndex. Every output gets its own copy of the shared skeleton.
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVSplitImportedMeshLODSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationSplitImportedMeshLOD")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::PointData, EPVRenderType::Mesh }; }
	virtual TArray<EPVRenderType> GetSupportedRenderTypes() const override { return TArray{ EPVRenderType::PointData, EPVRenderType::Mesh }; }
#endif

	// Shared by OutputPinProperties and the element so emitted data lands on the pin the graph shows.
	static FName GetLODPinLabel(int32 InLODIndex);

	// Pin layout is fixed at graph-edit time, so the user sets the expected LOD count; entries whose
	// SourceLODIndex falls outside [0, NumLODs) are dropped and logged. ClampMax mirrors NumPVMeshImportLODs (8).
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "1", ClampMax = "8", UIMin = "1", UIMax = "8", Tooltip = "How many LOD output pins to expose. Set this to match the number of LODs in the incoming bundle; LODs beyond this count are dropped."))
	int32 NumLODs = 2;

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

class FPVSplitImportedMeshLODElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
