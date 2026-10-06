// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFLayerContentProviderWithInput.h"

#include "AnimNodes/UAFNestedLayerInputNode.h"
#include "UAFLayeringStyle.h"
#include "Layers/UAFLayer.h"
#include "UAF/AnimNodes/UAFReadPoseFromCacheNode.h"
#include "Widgets/SLayerMemberView.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "UAFLayerContentProviderWithInput"

bool FUAFLayerContentProviderWithInput::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	UE::UAF::FUAFAnimNodeDescEx InputPoseNodeDesc;

	if (UsesInputPose() && !CreateInputPoseAnimNodeDesc(LayerCreationContext, InputPoseNodeDesc))
	{
		return false;
	}

	return CreateContentAnimNodeDescWithInput(LayerCreationContext, InputPoseNodeDesc, OutAnimNodeData);
}

bool FUAFLayerContentProviderWithInput::CreateInputPoseAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutInputPoseNodeDesc) const
{
	switch (InputSource)
	{
	case EUAFLayerContentInputSource::PreviousLayerOutput:
		{
			// Pushes a copy of the pose already on the evaluation stack, which leaves the previous layer's output in place for this layer's blend to consume as its own input.
			OutInputPoseNodeDesc = UE::UAF::FUAFAnimNodeDescEx::Make(TInstancedStruct<UE::UAF::Layering::FUAFNestedLayerInputNodeDesc>::Make(), {});
			return true;
		}
	case EUAFLayerContentInputSource::CachedPose:
		{
			if (!InputCachedPoseName.HasBinding() && InputCachedPoseName.GetConstantValue().IsNone())
			{
				LayerCreationContext.CompileSettings.ReportErrorf(
					TEXT("Layer [%s] sources its content input from a cached pose but no cached pose is configured."),
					LayerCreationContext.Layer != nullptr ? *LayerCreationContext.Layer->GetLayerName().ToString() : TEXT("[INVALID]"));
				return false;
			}

			TInstancedStruct<UE::UAF::FUAFReadPoseFromCacheNodeDesc> CachedPoseAnimNodeDesc = TInstancedStruct<UE::UAF::FUAFReadPoseFromCacheNodeDesc>::Make();
			CachedPoseAnimNodeDesc->CachedPoseName = InputCachedPoseName;
			OutInputPoseNodeDesc = UE::UAF::FUAFAnimNodeDescEx::Make(CachedPoseAnimNodeDesc, {});
			return true;
		}
	case EUAFLayerContentInputSource::Custom:
		{
			if (!CustomInputPose.IsValid())
			{
				LayerCreationContext.CompileSettings.ReportErrorf(
					TEXT("Layer [%s] sources its content input from a custom subtree but none has been authored."),
					LayerCreationContext.Layer != nullptr ? *LayerCreationContext.Layer->GetLayerName().ToString() : TEXT("[INVALID]"));
				return false;
			}

			OutInputPoseNodeDesc = CustomInputPose;
			return true;
		}
	case EUAFLayerContentInputSource::None:
	default:
		{
			// No input created by the layer configuration - will fall back to the content nodes default input
			return true;
		}
	}
}

TSharedRef<SWidget> FUAFLayerContentProviderWithInput::CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator)
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			SNew(SHorizontalBox)
			.Visibility_Lambda([this]() -> EVisibility
				{
					return UsesInputPose() ? EVisibility::Visible : EVisibility::Collapsed;
				})
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(16.0f)
				.HeightOverride(16.0f)
				[
					SNew(SImage)
					.Image(FUAFLayeringStyle::Get().GetBrush("Layer.NestedLayerPoseIconSmall"))
					.ColorAndOpacity(FUAFLayeringStyle::Get().GetSlateColor("Layer.Colors.NestedInputIndicator"))
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(UE::UAF::Layering::SLayerMemberView)
				.RowGenerator(LayerRowGenerator)
				.Member(GET_MEMBER_NAME_CHECKED(FUAFLayerContentProviderWithInput, InputSource))
				.ToolTip(LOCTEXT("InputSourceTooltip", "Where the content of this layer reads the input pose it consumes from."))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(UE::UAF::Layering::SLayerMemberView)
				.RowGenerator(LayerRowGenerator)
				.Member(GET_MEMBER_NAME_CHECKED(FUAFLayerContentProviderWithInput, InputCachedPoseName))
				.ToolTip(LOCTEXT("InputCachedPoseTooltip", "The cached pose to feed into the content of this layer."))
				.Visibility_Lambda([this]() -> EVisibility
				{
					// Only show this row if cached poses are used
					return InputSource == EUAFLayerContentInputSource::CachedPose ? EVisibility::Visible : EVisibility::Collapsed;
				})
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			CreateContentBodyWidget(InLayer, LayerRowGenerator)
		];
}

#undef LOCTEXT_NAMESPACE //UAFLayerContentProviderWithInput
