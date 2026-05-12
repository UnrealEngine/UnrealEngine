// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
 
#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "DataTypes/PVData.h"
#include "DataTypes/PVFoliageInfo.h"
#include "PVGrafterPaletteSettings.generated.h"


UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrafterPaletteSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
	UPVGrafterPaletteSettings();

	#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("Grafter Palette")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Green; }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryGrowthLabel", "Growth"); }

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::GrafterGrid }; }
	virtual TArray<EPVRenderType> GetSupportedRenderTypes() const override { return TArray{ EPVRenderType::GrafterGrid }; }
#endif
 
protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;
 
public:
	UPROPERTY(EditAnywhere, Category = "Graft Skeletons", Meta = (ShowOnlyInnerProperties, FullyExpand="true"))
	TArray<FPVFoliageAttributes> GrafterInfos;
};
 
class FPVGrafterPaletteElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
	virtual bool ShouldComputeFullOutputDataCrc(FPCGContext* Context) const override { return true; }
 
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
};