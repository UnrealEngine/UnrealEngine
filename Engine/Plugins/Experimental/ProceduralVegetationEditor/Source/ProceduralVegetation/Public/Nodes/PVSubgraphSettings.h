// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PCGSubgraph.h"
#include "ProceduralVegetation.h"
#include "Nodes/PVBaseSettings.h"
#include "PVSubgraphSettings.generated.h"

class UProceduralVegetationInstance;
class UProceduralVegetation;

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVSubgraphSettings : public UPCGBaseSubgraphSettings
{
	GENERATED_BODY()

public:
	UPVSubgraphSettings(const FObjectInitializer& InObjectInitializer);
	
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationSubgraph")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVSubgraphSettings", "NodeTitle", "Subgraph"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVSubgraphSettings", "NodeTooltip", "Create Procedural Vegetation subgraph"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::Black); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Subgraph; }
	virtual UObject* GetJumpTargetForDoubleClick() const override;
	virtual bool GetPinExtraIcon(const UPCGPin* InPin, FName& OutExtraIcon, FText& OutTooltip) const override { return false; }
	// TODO: rendering stuff
	// virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::PointData }; }
#endif
	
	//~UPCGSettings interface implementation
	virtual UPCGNode* CreateNode() const override;
	virtual FString GetAdditionalTitleInformation() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;
	virtual void SetSubgraphInternal(UPCGGraphInterface* InGraph) override;
	
#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	UPROPERTY(VisibleAnywhere, Category = Properties, Instanced, meta = (NoResetToDefault))
	TObjectPtr<UProceduralVegetationInstance> SubgraphInstance;
	
public:
	
	virtual UPCGGraphInterface* GetSubgraphInterface() const override;

	virtual UPCGGraphInterface* GetOriginalSubgraphInterface() const override { return SubgraphInstance->GraphInstance; }
};