// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFLayerContentProviderWithInput.h"

#include "UAFMontageProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider to support legacy montages
USTRUCT(DisplayName="Montage Layer")
struct FUAFMontageProvider : public FUAFLayerContentProviderWithInput
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;

protected:
	virtual bool CreateContentAnimNodeDescWithInput(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, const UE::UAF::FUAFAnimNodeDescEx& InputPoseNodeDesc, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateContentBodyWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator) override;

private:
	// The name of this slot.
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	FName SlotName = NAME_None;

	// If true it will always update the source input, even when montages are fully blended in.
	// Only applicable for trait data, anim nodes currently have no equivalent.
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	bool bAlwaysUpdateSource = false;

	// Disables synchronization for this slot even if the playing montage has a sync group setup.
	// Only applicable for trait data, anim nodes currently have no equivalent.
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	bool bDisableSynchronization = false;
};


