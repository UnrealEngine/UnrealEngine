// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFLayerAssetProvider.h"

#include "AnimNextAnimGraphSettings.h"
#include "AnimNextController.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "AssetThumbnail.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Factory/AnimGraphFactory.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "Layers/UAFLayer.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "TraitCore/Trait.h"
#include "Traits/BlendStackTrait.h"
#include "Traits/LayerAssetDataTraitData.h"
#include "Traits/SubGraphHostTraitData.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "UAFLayerAssetContentProvider"

URigVMPin* FUAFLayerAssetProvider::CreateLayerContentTrait(UE::UAF::Layering::FLayerCreationContext& LayerCreationContext)
{
	LayerCreationContext.LastNodeLocation += FVector2D(0.0f, 500.0f);
	URigVMUnitNode* ContentHostTraitStackNode = LayerCreationContext.GraphController->AddUnitNode(FRigUnit_AnimNextTraitStack::StaticStruct(), FRigVMStruct::ExecuteName, LayerCreationContext.LastNodeLocation, FString(), false);
	if (ContentHostTraitStackNode == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create trait stack to host layer content."));
		return nullptr;
	}
	
	// TODO: We likely could unify this approach and not differentiate between graphs and other assets
	if (UUAFAnimGraph* AnimationGraph = Cast<UUAFAnimGraph>(LayerAsset))
	{
		FAnimNextSubGraphHostTraitSharedData DefaultSubGraphData;
		DefaultSubGraphData.AnimationGraph = AnimationGraph;
		
		const FName SubGraphHostTraitName = LayerCreationContext.GraphController->AddTraitStruct(ContentHostTraitStackNode, TInstancedStruct<FAnimNextSubGraphHostTraitSharedData>::Make(DefaultSubGraphData), INDEX_NONE, false, false);
		if (SubGraphHostTraitName.IsNone())
		{
			LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create SubGraphHost Trait."));
			return nullptr;
		}
		
		// Expand trait pin per default 
		URigVMPin* TraitPin = ContentHostTraitStackNode->FindTrait(SubGraphHostTraitName);
		LayerCreationContext.GraphController->SetPinExpansion(TraitPin->GetPinPath(), true, false);
	}
	else
	{
		// Create Blend stack trait
		const FName BlendStackTraitName = LayerCreationContext.GraphController->AddTraitStruct(ContentHostTraitStackNode, TInstancedStruct<FAnimNextBlendStackCoreTraitSharedData>::Make(), INDEX_NONE, false, false);
		if (BlendStackTraitName.IsNone())
		{
			LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create Blend Stack Trait."));
			return nullptr;
		}
		
		// Create asset data provider trait 
		FUAFLayerAssetDataTraitSharedData AssetDataDefaults;
		AssetDataDefaults.Asset = LayerAsset;
		
		const FName AssetDataTraitName = LayerCreationContext.GraphController->AddTraitStruct(ContentHostTraitStackNode, TInstancedStruct<FUAFLayerAssetDataTraitSharedData>::Make(AssetDataDefaults), INDEX_NONE, false, false);
		if (AssetDataTraitName.IsNone())
		{
			LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create Layer Asset DataTrait."));
			return nullptr;
		}
		
		URigVMPin* TraitPin = ContentHostTraitStackNode->FindTrait(AssetDataTraitName);
		LayerCreationContext.GraphController->SetPinExpansion(TraitPin->GetPinPath(), true, false);
	}

	URigVMPin* BlendTraitStackResult = ContentHostTraitStackNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextTraitStack, Result));
	if (BlendTraitStackResult == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to retrieve Result pin from trait stack"));
		return nullptr;
	}
	
	return BlendTraitStackResult;
}

void FUAFLayerAssetProvider::SetLayerAsset(UObject* InNewAsset)
{
	const FScopedTransaction Transaction(LOCTEXT("OnLayerAssetSelectionChangedAction", "Set Layer Asset"));
	if (OuterLayer.IsValid())
	{
		OuterLayer->Modify();
	}
	
	LayerAsset = InNewAsset;
	
	if (OuterLayer.IsValid())
	{
		OuterLayer->BroadcastModified(EAnimNextEditorDataNotifType::PropertyChanged);
	}
}

void FUAFLayerAssetProvider::OnLayerAssetSelectionChanged(const FAssetData& InAssetData)
{
	UObject* Obj = Cast<UObject>(InAssetData.GetAsset());
	SetLayerAsset(Obj);
}

TSharedRef<SWidget> FUAFLayerAssetProvider::CreateLayerContentWidget(UUAFLayer* InLayer)
{
	OuterLayer = InLayer;

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.VAlign(EVerticalAlignment::VAlign_Center)
		[
			SNew(SObjectPropertyEntryBox)
				.AllowedClass(UObject::StaticClass())
				.DisplayThumbnail(true)
				.DisplayCompactSize(false)
				.OnShouldFilterAsset_Lambda([](const FAssetData& AssetData)
					{
						TArray<UClass*> AllowedClasses = UAnimNextAnimGraphSettings::GetAllowedAssetClasses();
						return (AllowedClasses.Contains(AssetData.GetClass()) == false);
					})
				.ObjectPath_Lambda([this]()
					{
						if (LayerAsset)
						{
							return LayerAsset->GetPathName();
						}
						return FString();
					})
				.OnObjectChanged_Raw(this, &FUAFLayerAssetProvider::OnLayerAssetSelectionChanged)
				.ThumbnailPool(MakeShared<FAssetThumbnailPool>(1))
				
		];
}

#undef LOCTEXT_NAMESPACE //UAFLayerAssetContentProvider

