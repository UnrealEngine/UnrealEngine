// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGMegaPlantData.h"
#include "PCGMegaPlantFoliage.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantFoliageSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantFoliage")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantFoliage", "NodeTitle", "Foliage Palette"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantFoliage", "NodeTooltip", "Foliage setup for the tree"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Green; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{EMegaPlantRenderType::Mesh, EMegaPlantRenderType::Foliage}; }

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

protected:
	UPROPERTY()
	FGuid ReferencedMegaPlantData;

	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Meshes", meta=(PinHiddenByDefault, InlineEditConditionToggle))
	bool bOverrideFoliage = false;

	UPROPERTY(EditAnywhere, Category = "Meshes", Meta = (EditCondition="bOverrideFoliage", AllowedClasses = "/Script/Engine.StaticMesh,/Script/Engine.SkeletalMesh"))
	TArray<TSoftObjectPtr<UObject>> FoliageMeshes;
};

class FPCGMegaPlantFoliageElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;

public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
};
