// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "Implementations/MegaPlantRemoveBranches.h"
#include "PCGMegaPlantRemoveBranches.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantRemoveBranchesSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantRemoveBranches")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantScale", "NodeTitle", "Remove Branches"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantScale", "NodeTooltip", "Remove branches on the basis of selected criteria"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{ EMegaPlantRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category = Settings)
	ERemoveBranchesBasis BranchRemoveBasis = ERemoveBranchesBasis::Length;

	UPROPERTY(EditAnywhere, Category = Settings, meta=(ClampMin = 0f, ClampMax = 10.0f, UIMin = 0f, UIMax = 1.0f))
	float Threshold = 0;
};

class FPCGMegaPlantRemoveBranchesElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
