// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAFLayerContentProviderBase.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"

#include "UAFNestedInputProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider that uses the parents input as content for this layer e.g. using an outer layer stack's layer output as input to this layer stack.
USTRUCT(DisplayName="Nested Input Layer")
struct FUAFNestedInputProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;
	virtual bool CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator) override;
	virtual UE::UAF::Layering::ESupportedLayers GetSupportedLayers() const override { return UE::UAF::Layering::ESupportedLayers::BaseLayerOnly; }

#if WITH_EDITORONLY_DATA
	// No FUAFAnimNodeDescEx holds ModifierNodes, so the provider converts old modifiers itself when it loads or imports.
	void PostSerialize(const FArchive& Ar);
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
#endif

private:
	// Optional list of modifiers to apply to the outer pose input.
	// Modifiers are applied in the order they are added (first wraps the outer pose input).
	UPROPERTY(EditAnywhere, Category = "Data", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>> ModifierNodes;
};

template<>
struct TStructOpsTypeTraits<FUAFNestedInputProvider> : public TStructOpsTypeTraitsBase2<FUAFNestedInputProvider>
{
#if WITH_EDITORONLY_DATA
	enum
	{
		WithPostSerialize = true,
		WithImportTextItem = true,
	};
#endif
};
