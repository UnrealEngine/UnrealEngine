// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFLayerContentProviderBase.h"

#include "UAFMontageProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider to support legacy montages
USTRUCT(DisplayName="Montage Layer")
struct FUAFMontageProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;
	virtual bool CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator) override;

private:
	// The name of this slot 
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	FName SlotName = NAME_None;
	
	// If true it will always update the source input, even when montages are fully blended in 
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	bool bAlwaysUpdateSource = false;
	
	// Disables synchronization for this slot even if the playing montage has a sync group setup 
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	bool bDisableSynchronization = false;
};


