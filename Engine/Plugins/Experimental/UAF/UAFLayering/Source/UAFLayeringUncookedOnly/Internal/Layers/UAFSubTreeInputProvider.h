// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAFLayerContentProviderBase.h"
#include "BindableValue/UAFBindableTypes.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFSubTreeInput.h"

#include "UAFSubTreeInputProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider that plays a pose supplied through a UAF Sub Tree Input parameter variable.
USTRUCT(DisplayName="Sub Tree Input Layer")
struct FUAFSubTreeInputProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;
	virtual bool CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator) override;

#if WITH_EDITORONLY_DATA
	// No FUAFAnimNodeDescEx holds ModifierNodes, so the provider converts old modifiers itself when it loads or imports.
	void PostSerialize(const FArchive& Ar);
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
#endif

private:
	// The UAF Sub Tree Input parameter variable supplying the pose for this layer.
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (RequireBinding))
	FBindableStruct Input = FBindableStruct(UE::UAF::FUAFSubTreeInput::StaticStruct());

	// Optional list of modifiers to apply to the sub tree input pose.
	// Modifiers are applied in the order they are added (first wraps the sub tree input).
	UPROPERTY(EditAnywhere, Category = "Data", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>> ModifierNodes;
};

template<>
struct TStructOpsTypeTraits<FUAFSubTreeInputProvider> : public TStructOpsTypeTraitsBase2<FUAFSubTreeInputProvider>
{
#if WITH_EDITORONLY_DATA
	enum
	{
		WithPostSerialize = true,
		WithImportTextItem = true,
	};
#endif
};