// Copyright Epic Games, Inc. All Rights Reserved.


#include "Layers/UAFLayerAssetProvider.h"

#include "AnimNextAnimGraphSettings.h"
#include "AnimNextController.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "UAFAnimNodeDescFactory.h"
#include "UAFLayeringStyle.h"
#include "UAFLayeringUtils.h"
#include "UAFLayerStack_EditorData.h"
#include "UncookedOnlyUtils.h"
#include "Factory/AnimGraphFactory.h"
#include "Graph/RigUnit_AnimNextTraitStack.h"
#include "Layers/UAFBaseLayer.h"
#include "Layers/UAFLayer.h"
#include "Layers/UAFNestedInputProvider.h"
#include "RigVMCore/RigVMStruct.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "TraitCore/Trait.h"
#include "Traits/BlendStackTrait.h"
#include "Traits/LayerAssetDataTraitData.h"
#include "UAF/UAFAssetFactory.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "Widgets/Layout/SBox.h"
#include "UObject/SoftObjectPath.h"
#include "UAFLayerStack.h"
#include "ThumbnailRendering/ThumbnailManager.h"

#define LOCTEXT_NAMESPACE "UAFLayerAssetContentProvider"

URigVMPin* FUAFLayerAssetProvider::CreateLayerContentTrait(UE::UAF::Layering::FLayerTraitCreationContext& LayerCreationContext)
{
	if (IsObjectOwningLayerStack(LayerAsset))
	{
		LayerCreationContext.CompileSettings.ReportError(FString::Printf(
				TEXT("Can not set the owning layer stack as a source asset for this layer [%s]"), OuterLayer.IsValid() ? *OuterLayer->GetLayerName().ToString() : TEXT("[INVALID]")));
		return nullptr;
	}
	
	LayerCreationContext.LastNodeLocation += FVector2D(0.0f, 500.0f);
	URigVMUnitNode* ContentHostTraitStackNode = LayerCreationContext.GraphController->AddUnitNode(FRigUnit_AnimNextTraitStack::StaticStruct(), FRigVMStruct::ExecuteName, LayerCreationContext.LastNodeLocation, FString(), false);
	if (ContentHostTraitStackNode == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create trait stack to host layer content."));
		return nullptr;
	}
	
	// Create blend stack trait
	const FName BlendStackTraitName = LayerCreationContext.GraphController->AddTraitStruct(ContentHostTraitStackNode, TInstancedStruct<FAnimNextBlendStackCoreTraitSharedData>::Make(), INDEX_NONE, false, false);
	if (BlendStackTraitName.IsNone())
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create Blend Stack Trait."));
		return nullptr;
	}

	if (!AssetData.IsValid() && LayerAsset)
	{
		AssetData = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(LayerAsset);
		if (!AssetData.IsValid())
		{
			LayerCreationContext.CompileSettings.ReportError(FString::Printf(
				TEXT("Could not create asset data for layer %s. Consider changing the asset on the layer to a supported type."),
				OuterLayer.IsValid() ? *OuterLayer->GetLayerName().ToString() : TEXT("[INVALID]")));
		}
	}
	
	// Create asset data provider trait 
	FUAFLayerAssetDataTraitSharedData AssetDataDefaults;
	AssetDataDefaults.GraphAssetHandle = AssetData;
	
	const FName AssetDataTraitName = LayerCreationContext.GraphController->AddTraitStruct(ContentHostTraitStackNode, TInstancedStruct<FUAFLayerAssetDataTraitSharedData>::Make(AssetDataDefaults), INDEX_NONE, false, false);
	if (AssetDataTraitName.IsNone())
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to create LayerAssetData Trait."));
		return nullptr;
	}
	
	// Expand trait pin per default
	URigVMPin* TraitPin = ContentHostTraitStackNode->FindTrait(AssetDataTraitName);
	LayerCreationContext.GraphController->SetPinExpansion(TraitPin->GetPinPath(), true, false);
	
	// Return the result pin of the trait stack to allow building of the graph
	URigVMPin* BlendTraitStackResult = ContentHostTraitStackNode->FindPin(GET_MEMBER_NAME_STRING_CHECKED(FRigUnit_AnimNextTraitStack, Result));
	if (BlendTraitStackResult == nullptr)
	{
		LayerCreationContext.CompileSettings.ReportError(TEXT("Failed to retrieve Result pin from trait stack"));
		return nullptr;
	}
	
	return BlendTraitStackResult;
}

bool FUAFLayerAssetProvider::CreateLayerContentAnimNodeDesc(const UE::UAF::Layering::FLayerAnimNodeCreationContext& LayerCreationContext, UE::UAF::FUAFAnimNodeDescEx& OutAnimNodeData)
{
	if (IsObjectOwningLayerStack(LayerAsset))
	{
		LayerCreationContext.CompileSettings.ReportError(FString::Printf(
				TEXT("Can not set the owning layer stack as a source asset for this layer [%s]"), OuterLayer.IsValid() ? *OuterLayer->GetLayerName().ToString() : TEXT("[INVALID]")));
		return false;
	}
	
	if (!LayerAssetAnimNodeDesc.IsValid() && LayerAsset)
	{
		if (UE::UAF::FUAFAnimNodeDataFactory::IsAssetRegistered(LayerAsset->GetClass()))
		{
			LayerAssetAnimNodeDesc.SetBase(UE::UAF::FUAFAnimNodeDataFactory::CreateUAFAnimNodeDataFromObject(LayerAsset));
			if (!LayerAssetAnimNodeDesc.IsValid())
			{
				LayerCreationContext.CompileSettings.ReportError(FString::Printf(
					TEXT("Could not create anim node data from asset %s on layer %s."),
					*GetNameSafe(LayerAsset), OuterLayer.IsValid() ? *OuterLayer->GetLayerName().ToString() : TEXT("[INVALID]")));
			}
		}
		else
		{
			LayerCreationContext.CompileSettings.ReportError(FString::Printf(
				TEXT("Could not retrieve anim node data for layer %s. Consider setting the Generation Mode on the layer stack to not generate AnimNode data or change the asset on the layer to a supported type."),
				OuterLayer.IsValid() ? *OuterLayer->GetLayerName().ToString() : TEXT("[INVALID]")));
		}
	}
	
	OutAnimNodeData = LayerAssetAnimNodeDesc;
	return LayerAssetAnimNodeDesc.IsValid();
}

TSharedRef<SWidget> FUAFLayerAssetProvider::CreateLayerContentWidget(UUAFLayer* InLayer, const TSharedRef<IPropertyRowGenerator>& LayerRowGenerator)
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
				.OnShouldFilterAsset_Lambda([this](const FAssetData& InAssetData)
					{
						// Filter the owning layer stack of this layer to avoid circular references
						bool bIsOwningAsset = IsObjectOwningLayerStack(InAssetData.GetSoftObjectPath());
						
						// Filter out classes we know we cannot create data for
						const TArray<UClass*> AllowedAnimNodeClasses = UE::UAF::FUAFAnimNodeDataFactory::GetRegisteredObjectClasses();
						const TArray<UClass*> AllowedTraitClasses = UE::UAF::FAssetDataFactory::GetRegisteredObjectClasses();
						const bool bIsAllowedClass = AllowedAnimNodeClasses.Contains(InAssetData.GetClass()) || AllowedTraitClasses.Contains(InAssetData.GetClass());
						
						return (!bIsAllowedClass || bIsOwningAsset);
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
				.ThumbnailPool(UThumbnailManager::Get().GetSharedThumbnailPool())
		];
}

bool FUAFLayerAssetProvider::GetIndicatorConfigOverride(UE::UAF::Layering::FLayerIndicatorConfig& OutIndicator) const
{
	// If the content of this layer is a nested layer stack that uses this layers stack output as input we want to override the indicator
	const UUAFLayerStack* NestedLayerStack = Cast<UUAFLayerStack>(LayerAsset);
	if (NestedLayerStack == nullptr)
	{
		return false;
	}

	const UUAFLayerStack_EditorData* NestedEditorData = UE::UAF::UncookedOnly::FUtils::GetEditorData<UUAFLayerStack_EditorData>(NestedLayerStack);
	if (NestedEditorData == nullptr)
	{
		return false;
	}

	// Only the base layer is considered: it is the one that consumes the pose this layer hands to the nested stack.
	UUAFBaseLayer* NestedBaseLayer = NestedEditorData->GetBaseLayer();
	if (NestedBaseLayer == nullptr || !NestedBaseLayer->IsLayerContentProviderValid())
	{
		return false;
	}

	if (NestedBaseLayer->GetLayerContentProvider().GetScriptStruct() != FUAFNestedInputProvider::StaticStruct())
	{
		return false;
	}

	OutIndicator.Color = FUAFLayeringStyle::Get().GetSlateColor("Layer.Colors.NestedInputIndicator");
	OutIndicator.ToolTip = LOCTEXT("NestedInputIndicatorTooltip", "The layer stack in this layer uses the output pose of the previous layer in this stack as base layer input.");
	return true;
}

bool FUAFLayerAssetProvider::IsObjectOwningLayerStack(const FSoftObjectPath& InObjectPath) const
{
	bool bIsOwningAsset = false;
	if (InObjectPath.IsValid())
	{
		const UUAFLayerStack* LayerStack = OuterLayer.IsValid() ? OuterLayer->GetTypedOuter<UUAFLayerStack>() : nullptr;
		if (LayerStack)
		{
			const FSoftObjectPath LayerStackPath = FSoftObjectPath::ConstructFromObject(LayerStack);
			bIsOwningAsset = InObjectPath == LayerStackPath;
		}
	}
	
	return bIsOwningAsset;
}

bool FUAFLayerAssetProvider::IsObjectOwningLayerStack(const TObjectPtr<UObject> InObject) const
{
	return InObject ? IsObjectOwningLayerStack(FSoftObjectPath::ConstructFromObject(InObject)) : false;
}

void FUAFLayerAssetProvider::SetOwningLayer(UUAFLayer* InOwningLayer)
{
	OuterLayer = InOwningLayer;
}

void FUAFLayerAssetProvider::SetLayerAsset(UObject* InNewAsset)
{
	if (!OuterLayer.IsValid())
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("OnLayerAssetSelectionChangedAction", "Set Layer Asset"));
	
	OuterLayer->Modify();
	
	AssetData.Reset();

	LayerAssetAnimNodeDesc.ResetBase();
	LayerAsset = InNewAsset;
	
	const UUAFLayerStack_EditorData* EditorData = OuterLayer->GetTypedOuter<UUAFLayerStack_EditorData>();
	if (LayerAsset && EditorData)
	{
		if (EditorData->ShouldCreateAnimNodeData())
		{
			if (UE::UAF::FUAFAnimNodeDataFactory::IsAssetRegistered(LayerAsset->GetClass()))
			{
				LayerAssetAnimNodeDesc.SetBase(UE::UAF::FUAFAnimNodeDataFactory::CreateUAFAnimNodeDataFromObject(LayerAsset));
			}
			else
			{
				UE_LOGFMT(LogAnimation, Error, "Object type {ObjectType} in Layer {LayerName} is not supported for AnimNodes", GetNameSafe(LayerAsset->GetClass()), OuterLayer->GetLayerName());
			}
		}

		if (EditorData->ShouldCreateTraitData())
		{
			AssetData = UE::UAF::FAssetDataFactory::CreateUAFAssetDataFromObject<FUAFGraphFactoryAsset>(LayerAsset);
		}
	}
	
	OuterLayer->BroadcastModified(EAnimNextEditorDataNotifType::PropertyChanged);
}

void FUAFLayerAssetProvider::OnLayerAssetSelectionChanged(const FAssetData& InAssetData)
{
	UObject* Obj = Cast<UObject>(InAssetData.GetAsset());
	SetLayerAsset(Obj);
}

#if WITH_EDITOR
void FUAFLayerAssetProvider::GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const
{
	OutReferencedObjects.Add(LayerAsset);
}
#endif

#if WITH_EDITORONLY_DATA
void FUAFLayerAssetProvider::PostSerialize(const FArchive& Ar)
{
	if (Ar.IsLoading())
	{
		if (LayerAsset == nullptr)
		{
			if (AssetData.IsValid())
			{
				TArray<const UObject*> ReferencedObjects;
				AssetData->GetObjectReferences(ReferencedObjects);
				if (ReferencedObjects.Num() > 0)
				{
					LayerAsset = const_cast<UObject*>(ReferencedObjects[0]);
				}
			}
			else if (LayerAssetAnimNodeDesc.GetBase().IsValid())
			{
				if (const UE::UAF::IUAFAnimNodeDescHasAsset* HasAsset = LayerAssetAnimNodeDesc.GetBase()->FindInterface<
					UE::UAF::IUAFAnimNodeDescHasAsset>())
				{
					if (UObject* Asset = HasAsset->GetAsset())
					{
						LayerAsset = Asset;
					}
				}
			}
		}
	}
}

#endif

#undef LOCTEXT_NAMESPACE //UAFLayerAssetContentProvider

