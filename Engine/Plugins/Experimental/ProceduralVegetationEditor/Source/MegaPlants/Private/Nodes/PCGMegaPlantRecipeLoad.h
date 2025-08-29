// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MegaPlantRecipeDataAsset.h"

#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGSettings.h"

#include "PCGMegaPlantRecipeLoad.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantRecipeLoadSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantRecipeLoad")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantRecipeLoad", "NodeTitle", "MegaPlant Recipe Load"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantRecipeLoad", "NodeTooltip", "Load a MegaPlant recipe"); }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{ EMegaPlantRenderType::Skeleton }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Recipe")
	TObjectPtr<UMegaPlantRecipeDataAsset> RecipeDataAsset = nullptr;
};

class FPCGMegaPlantRecipeLoadElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
