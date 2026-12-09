// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Layers/UAFSubTreeInputProvider.h"

#include "Layers/UAFLayer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescUpgrade.h"
#include "UAF/AnimNodes/UAFSubTreeInputNode.h"
#include "Widgets/SLayerMemberView.h"

#define LOCTEXT_NAMESPACE "UAFSubTreeInputProvider"

URigVMPin* FUAFSubTreeInputProvider::CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext)
{
	LayerCreationContext.CompileSettings.ReportError(
		TEXT("Sub Tree Input content providers are not supported in a trait based context. Consider changing the generation mode on the layer stack to AnimNodeOnly."));
	return nullptr;
}

bool FUAFSubTreeInputProvider::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	// An unbound input still compiles.
	// The node outputs a null pose at runtime.
	if (!Input.HasBinding())
	{
		LayerCreationContext.CompileSettings.ReportWarningf(
			TEXT("Layer [%s] has no sub tree input bound and will output a null pose. Bind it to a Parameter variable of type UAF Sub Tree Input."),
			LayerCreationContext.Layer != nullptr ? *LayerCreationContext.Layer->GetLayerName().ToString() : TEXT("[INVALID]"));
	}

	TInstancedStruct<UE::UAF::FUAFSubTreeInputNodeDesc> SubTreeInputNodeDesc = TInstancedStruct<UE::UAF::FUAFSubTreeInputNodeDesc>::Make();
	SubTreeInputNodeDesc->Input = Input;

	OutAnimNodeData = UE::UAF::FUAFAnimNodeDescEx::Make(SubTreeInputNodeDesc, ModifierNodes);
	return true;
}

TSharedRef<SWidget> FUAFSubTreeInputProvider::CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator)
{
	return SNew(UE::UAF::Layering::SLayerMemberView)
		.RowGenerator(LayerRowGenerator)
		.Member(GET_MEMBER_NAME_CHECKED(FUAFSubTreeInputProvider, Input))
		.ToolTip(LOCTEXT("SubTreeInputTooltip", "The UAF Sub Tree Input parameter variable supplying the pose for this layer"));
}

#if WITH_EDITORONLY_DATA
void FUAFSubTreeInputProvider::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		UE::UAF::UpgradeModifierList(ModifierNodes);
	}
}

bool FUAFSubTreeInputProvider::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	// The default import with native overrides off, because this function is the native override.
	const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags, ErrorText, StaticStruct()->GetName(), /*bAllowNativeOverride*/ false);
	if (Result == nullptr)
	{
		return false;
	}

	Buffer = Result;
	UE::UAF::UpgradeModifierList(ModifierNodes);
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE //UAFSubTreeInputProvider