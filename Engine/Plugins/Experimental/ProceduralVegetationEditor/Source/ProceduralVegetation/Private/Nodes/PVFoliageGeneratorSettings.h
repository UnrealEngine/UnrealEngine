// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DataTypes/PVFoliageGeneratorInfo.h"
#include "DataTypes/PVFoliagePaletteMeshData.h"
#include "Nodes/PVBaseSettings.h"

#include "PVFoliageGeneratorSettings.generated.h"

/**
 * Turns a grown plant into a mesh that another plant's Foliage Palette can use in place of an authored asset.
 *
 * Each entry has its own input and output pin, so one node can produce several meshes.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVFoliageGeneratorSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
	UPVFoliageGeneratorSettings();

	UPROPERTY(VisibleAnywhere, Category = "Foliage Generator", meta = (Tooltip = "How the generated mesh is stored. Baked writes a saved asset that cooked content can reference, and is not implemented yet, so this stays on Transient."))
	EPVFoliagePaletteMeshBakeState MeshBakeState = EPVFoliagePaletteMeshBakeState::Transient;

	UPROPERTY(EditAnywhere, Category = "Meshes", meta = (PCG_NotOverridable, ShowOnlyInnerProperties, FullyExpand = "true", Tooltip = "Meshes this node produces.\n\nEach entry gets an input pin for the plant to merge and an output pin carrying the mesh it produced."))
	TArray<FPVFoliageGeneratorInfo> Entries;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName("ProceduralVegetationFoliageGenerator"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;

	// Nothing to draw while the output carries no mesh. The upstream Mesh Builder shows the same geometry.
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray<EPVRenderType>(); }

	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

	virtual void PostLoad() override;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	virtual FPCGElementPtr CreateElement() const override;

private:
	FName MakeUniqueEntryName(FName InBaseName, int32 InIndexToIgnore) const;
	void MakeEntryNamesUnique();
};

class FPVFoliageGeneratorElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;

	// Package creation and UStaticMesh::Build both assert on the game thread.
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }
};
