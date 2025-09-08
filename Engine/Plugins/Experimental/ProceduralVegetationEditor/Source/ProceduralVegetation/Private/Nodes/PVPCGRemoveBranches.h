// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "Implementations/PVRemoveBranches.h"
#include "PVPCGRemoveBranches.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGRemoveBranchesSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationRemoveBranches")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGRemoveBranches", "NodeTitle", "Remove Branches"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGRemoveBranches", "NodeTooltip", "Remove branches on the basis of selected criteria"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category = Settings)
	ERemoveBranchesBasis BranchRemoveBasis = ERemoveBranchesBasis::Length;

	UPROPERTY(EditAnywhere, Category = Settings, meta=(ClampMin = 0f, ClampMax = 10.0f, UIMin = 0f, UIMax = 1.0f))
	float Threshold = 0;
};

class FPVPCGRemoveBranchesElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
