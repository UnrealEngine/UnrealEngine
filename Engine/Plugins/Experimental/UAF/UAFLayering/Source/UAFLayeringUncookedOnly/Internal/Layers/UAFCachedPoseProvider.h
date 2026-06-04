// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IStructureDataProvider.h"
#include "UAFLayerContentProviderBase.h"
#include "BindableValue/UAFBindableTypes.h"

#include "UAFCachedPoseProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider to support applying cached poses
USTRUCT(DisplayName="Apply Cached Pose Layer")
struct FUAFCachedPoseProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;
	virtual bool CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer) override;

private:
	// The name of the cached pose to use 
	UPROPERTY(EditAnywhere, Category = "Layer|Content")
	FBindableName CachedPoseName;
	
	// Optional list of modifiers to apply to the cached pose 
	// Modifiers are applied in the order they are added (first wraps the cached pose)
	UPROPERTY(EditAnywhere, Category = "Data", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>> ModifierNodes;
};

namespace UE::UAF::Layering
{
	// IStructureDataProvider impl that exposes the inner FUAFCachedPoseProvider's struct to widgets e.g. to create single property view widgets
	class FCachedPoseLayerStructureDataProvider : public IStructureDataProvider
	{
	public:
		FCachedPoseLayerStructureDataProvider(TInstancedStruct<FUAFLayerContentProviderBase>* InBlendProvider)
			: LayerProvider(InBlendProvider)
		{}

		virtual bool IsValid() const override;
		virtual const UStruct* GetBaseStructure() const override;
		virtual void GetInstances(TArray<TSharedPtr<FStructOnScope>>& OutInstances, const UStruct* ExpectedBaseStructure) const override;

	protected:
		TInstancedStruct<FUAFLayerContentProviderBase>* LayerProvider = nullptr;
	};
}