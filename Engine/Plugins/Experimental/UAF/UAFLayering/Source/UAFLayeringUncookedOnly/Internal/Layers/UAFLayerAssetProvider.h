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
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// Note: We need to explicitly disable warnings on these constructors/operators for clang to be happy with deprecated variables
	// this is a requirement for clang to compile without warnings.
	FUAFLayerAssetProvider() = default;
	virtual ~FUAFLayerAssetProvider() override = default;
	FUAFLayerAssetProvider(const FUAFLayerAssetProvider&) = default;
	FUAFLayerAssetProvider(FUAFLayerAssetProvider&&) = default;
	FUAFLayerAssetProvider& operator=(const FUAFLayerAssetProvider&) = default;
	FUAFLayerAssetProvider& operator=(FUAFLayerAssetProvider&&) = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerCreationContext& LayerCreationContext) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer) override;

	void SetLayerAsset(UObject* InNewAsset);
	
private:
	void OnLayerAssetSelectionChanged(const FAssetData& InAssetData);
	
private:
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (GetAllowedClasses = "/Script/UAFAnimGraph.AnimNextAnimGraphSettings:GetAllowedAssetClasses"))
	TObjectPtr<UObject> LayerAsset = nullptr;

#if WITH_EDITORONLY_DATA
	UE_DEPRECATED(5.8, "Factory Parameters are not used directly anymore, instead it uses FUAFAssetData internally")
	UPROPERTY()
	FAnimNextFactoryParams Parameters_DEPRECATED;
#endif
	
	UPROPERTY()
	TWeakObjectPtr<UUAFLayer> OuterLayer = nullptr;
};
