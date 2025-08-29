// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Implementations/MegaPlantMesher.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGMegaPlantData.h"
#include "PCGMegaPlantMesher.generated.h"

class UMaterialInterface;

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantMesherSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantMesher")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantMesher", "NodeTitle", "Mesh Builder"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantMesher", "NodeTooltip", "Create a mesh for the skeleton"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::Cyan); }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{EMegaPlantRenderType::Mesh}; }

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual void PostLoad() override;
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

public:	
	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ShowOnlyInnerProperties))
	FMegaPlantMesherSettings MesherSettings;

	UFUNCTION()
	TArray<FString> GetPlantProfileOptions() const
	{
		return MesherSettings.PlantProfileOptions;
	}
};

class FPCGMegaPlantMesherElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
