// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFMontageProvider.h"

#include "AnimNextController.h"
#include "UAFLayerStack_EditorData.h"
#include "Components/HorizontalBox.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "Injection/MontageTrait.h"
#include "Layers/UAFLayer.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "UAFMontageProvider"

URigVMPin* FUAFMontageProvider::CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext)
{
	LayerCreationContext.LastNodeLocation += FVector2D(0.0f, 500.0f);
	
	// Create trait stack
	URigVMUnitNode* MontageTraitStackNode = LayerCreationContext.GraphController->AddUnitNode(FRigUnit_AnimNextTraitStack::StaticStruct(), FRigVMStruct::ExecuteName, LayerCreationContext.LastNodeLocation, FString(), false);
	if (MontageTraitStackNode == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create trait stack to host layer content."));
		return nullptr;
	}
	
	// Create legacy montage trait 
	FUAFMontageTraitSharedData DataDefaults;
	DataDefaults.SlotName = SlotName;
	DataDefaults.bAlwaysUpdateSource = bAlwaysUpdateSource;
	DataDefaults.bDisableSynchronization = bDisableSynchronization;
	
	const FName MontageTraitName = LayerCreationContext.GraphController->AddTraitStruct(MontageTraitStackNode, TInstancedStruct<FUAFMontageTraitSharedData>::Make(DataDefaults), INDEX_NONE, false, false);
	if (MontageTraitName.IsNone())
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create Montage Trait."));
		return nullptr;
	}
	
	// return result pin to connect to the rest of the graph 
	URigVMPin* MontageTraitStackResult = MontageTraitStackNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextTraitStack, Result));
	if (MontageTraitStackResult == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to retrieve Result pin from trait stack"));
		return nullptr;
	}
	
	return MontageTraitStackResult;
}

bool FUAFMontageProvider::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	LayerCreationContext.CompileSettings.ReportError(
			"Montage content providers are not supported in an anim node based context. Consider changing the generation mode on the layer stack to Trait Only.");
	return false;
}

TSharedRef<SWidget> FUAFMontageProvider::CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator)
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(EVerticalAlignment::VAlign_Center)
		[
			SNew(SEditableTextBox)
			.ToolTipText(LOCTEXT("SlotNameLabel", "The name of the montage slot"))
			.Text(FText::FromName(SlotName))
			.OnTextCommitted_Lambda([this](const FText& Val, ETextCommit::Type TextCommitType)
			{
				SlotName = FName(Val.ToString());
			})
		];
}

#undef LOCTEXT_NAMESPACE //UAFMontageProvider
