// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UAFLayerContentProviderBase.h"
#include "Factory/AnimNextFactoryParams.h"
#include "UAFLayerAssetProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider to support any pose outputting asset 
USTRUCT()
struct FUAFLayerAssetProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()

public: 
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerCreationContext& LayerCreationContext) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer) override;

	void SetLayerAsset(UObject* InNewAsset);
	
private:
	void OnLayerAssetSelectionChanged(const FAssetData& InAssetData);
	
private:
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (GetAllowedClasses = "/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses"))
	TObjectPtr<UObject> LayerAsset = nullptr;

	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta=(FactorySourceProperty = "LayerAsset"))
	FAnimNextFactoryParams Parameters;
	
	UPROPERTY()
	TWeakObjectPtr<UUAFLayer> OuterLayer = nullptr;
};
