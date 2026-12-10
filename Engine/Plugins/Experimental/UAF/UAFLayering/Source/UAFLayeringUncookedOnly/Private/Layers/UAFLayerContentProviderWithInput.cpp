// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "Layers/UAFLayerContentProviderWithInput.h"

#include "AnimNodes/UAFCacheLayerInputNode.h"
#include "AnimNodes/UAFReadCachedLayerInputNode.h"
#include "UAFLayeringStyle.h"
#include "Layers/UAFLayer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescUpgrade.h"
#include "UAF/AnimNodes/UAFReadPoseFromCacheNode.h"
#include "Widgets/SLayerMemberView.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "UAFLayerContentProviderWithInput"

bool FUAFLayerContentProviderWithInput::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	const bool bReadsLayerInput = UsesInputPose() && InputSource == EUAFLayerContentInputSource::NestedInput;

	if (bReadsLayerInput && LayerCreationContext.LayerIndex < 0)
	{
		LayerCreationContext.CompileSettings.ReportErrorf(
			TEXT("Layer [%s] reads its layer input but has an invalid layer index (%d)."),
			LayerCreationContext.Layer != nullptr ? *LayerCreationContext.Layer->GetLayerName().ToString() : TEXT("[INVALID]"), LayerCreationContext.LayerIndex);
		return false;
	}

	UE::UAF::FUAFAnimNodeDescEx InputPoseNodeDesc;

	if (UsesInputPose() && !CreateInputPoseAnimNodeDesc(LayerCreationContext, InputPoseNodeDesc))
	{
		return false;
	}

	if (!CreateContentAnimNodeDescWithInput(LayerCreationContext, InputPoseNodeDesc, OutAnimNodeData))
	{
		return false;
	}

	for (const TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>& Modifier : ModifierNodes)
	{
		OutAnimNodeData.AddModifier(Modifier);
	}

	if (bReadsLayerInput)
	{
		// The cache node must wrap the authored modifiers too, so that its PreAnimOp runs first, while the layer input is still on top of the evaluation stack.
		// The modifiers UUAFLayer::CreateLayerContentAnimNodeDesc wraps around it afterwards only use PostAnimOps.
		UE::UAF::Layering::FUAFCacheLayerInputNodeDesc CacheDesc;
		CacheDesc.LayerIndex = LayerCreationContext.LayerIndex;
		OutAnimNodeData.AddModifier(TInstancedStruct<UE::UAF::Layering::FUAFCacheLayerInputNodeDesc>::Make(CacheDesc));
	}

	return true;
}

#if WITH_EDITORONLY_DATA
void FUAFLayerContentProviderWithInput::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UE::UAF::UpgradeModifierList(ModifierNodes);
	}
}

bool FUAFLayerContentProviderWithInput::ImportTextAndUpgradeModifiers(TNotNull<const UScriptStruct*> InStruct, const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	return FUAFLayerContentProviderBase::ImportTextAndUpgradeModifiers(InStruct, ModifierNodes, Buffer, PortFlags, Parent, ErrorText);
}
#endif

bool FUAFLayerContentProviderWithInput::CreateInputPoseAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutInputPoseNodeDesc) const
{
	switch (InputSource)
	{
	case EUAFLayerContentInputSource::NestedInput:
		{
			// Reads the layer input FUAFCacheLayerInputNode cached before the content evaluated, see CreateLayerContentAnimNodeDesc.
			UE::UAF::Layering::FUAFReadCachedLayerInputNodeDesc ReadDesc;
			ReadDesc.LayerIndex = LayerCreationContext.LayerIndex;
			OutInputPoseNodeDesc = UE::UAF::FUAFAnimNodeDescEx::Make(TInstancedStruct<UE::UAF::Layering::FUAFReadCachedLayerInputNodeDesc>::Make(ReadDesc), {});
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
				.Property(FUAFLayerContentProviderWithInput::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FUAFLayerContentProviderWithInput, InputSource)))
				.ToolTip(LOCTEXT("InputSourceTooltip", "Where the content of this layer reads the input pose it consumes from."))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(UE::UAF::Layering::SLayerMemberView)
				.RowGenerator(LayerRowGenerator)
				.Property(FUAFLayerContentProviderWithInput::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FUAFLayerContentProviderWithInput, InputCachedPoseName)))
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
