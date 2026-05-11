// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PCGSubgraph.h"
#include "PVPointScatterSettings.generated.h"

UCLASS(BlueprintType, HideCategories=(Debug), ClassGroup = (Procedural))
class UPVPointScatterSettings : public UPCGSubgraphSettings
{
	GENERATED_BODY()
public:
	UPVPointScatterSettings(const FObjectInitializer& InObjectInitializer);
	
	virtual bool IsDynamicGraph() const override { return true; }
	virtual FString GetAdditionalTitleInformation() const override { return FString(""); }
	
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("PointScatter")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("UPVPointScatterSettings", "NodeTitle", "Point Scatter"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("UPVPointScatterSettings", "NodeTooltip", "Scatter Points using a PCG Graph"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("EFB09EFF"))); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
	virtual bool GetPinExtraIcon(const UPCGPin* InPin, FName& OutExtraIcon, FText& OutTooltip) const override { return false; }
	// TODO: rendering stuff
	// virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::PointData }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
	virtual bool HasExecutionDependencyPin() const override { return false; }
};

class FPVPointScatterElement : public FPCGSubgraphElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
