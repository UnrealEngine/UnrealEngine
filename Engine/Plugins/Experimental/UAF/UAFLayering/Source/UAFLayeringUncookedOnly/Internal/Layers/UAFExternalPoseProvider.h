// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UAFLayerContentProviderBase.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimOps/UAFRetargetMethodDesc.h"
#include "Variables/UAFInputVariableReference.h"

#include "UAFExternalPoseProvider.generated.h"

class UUAFLayer;
class SWidget;

// Layer content provider that takes its pose from a value bundle based variable
USTRUCT(DisplayName="External Pose Layer")
struct FUAFExternalPoseProvider : public FUAFLayerContentProviderBase
{
	GENERATED_BODY()
public:
	virtual URigVMPin* CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext) override;
	virtual bool CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData) override;
	virtual TSharedRef<SWidget> CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator) override;

private:
	// The Input-scope variable holding the pose to use as this layer's content
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (AllowedType = FUAFValueBundle))
	FUAFInputVariableReference ExternalPose;

	// The retarget method applied to the external pose when it originates from another skeleton.
	// Unset means plain remapping.
	UPROPERTY(EditAnywhere, Category = "Layer|Content", meta = (ExcludeBaseStruct))
	TInstancedStruct<UE::UAF::FUAFRetargetMethodDesc> RetargetMethod;

	// Optional list of modifiers to apply to the external pose
	// Modifiers are applied in the order they are added (first wraps the external pose)
	UPROPERTY(EditAnywhere, Category = "Data", meta = (ExcludeBaseStruct))
	TArray<TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>> ModifierNodes;
};
