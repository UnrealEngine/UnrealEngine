// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeWidget.h"
#include "CoreMinimal.h"
#include "DetailCategoryBuilder.h"
#include "IObjectChooser.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Modules/ModuleManager.h"
#include "ObjectChooserWidgetFactories.h"
#include "Editor/EditorEngine.h"
#include "Editor.h"
#include "AnimNode/UAFChooserPlayerNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeDataHasAsset.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeWidget"

namespace UE::UAF::ChooserEditor
{

using namespace UE::UAF::Chooser;

TSharedRef<SWidget> CreateUAFAnimNodeWidget(bool bReadOnly, UObject* TransactionObject, void* Value, UClass* ResultBaseClass,  UE::ChooserEditor::FChooserWidgetValueChanged ValueChanged)
{
	Chooser::FAnimNodeResult*  AnimNodeResult = static_cast<FAnimNodeResult*>(Value);

	FUAFAnimNodeData* AnimNodeData = AnimNodeResult->NodeData.GetMutablePtr();

	UObject* Asset = nullptr;

	if (AnimNodeData)
	{
		if (IUAFAnimNodeDataHasAsset* HasAsset = AnimNodeData->GetInterface<IUAFAnimNodeDataHasAsset>())
		{
			Asset = HasAsset->GetAsset();
		}
	}
	
	FAssetReferenceFilterContext AssetReferenceFilterContext;
	AssetReferenceFilterContext.AddReferencingAssets({&TransactionObject, 1});
	TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext) : nullptr;	
	
	return SNew(SObjectPropertyEntryBox)
		.IsEnabled(!bReadOnly)
		.AllowedClass(UObject::StaticClass())
		.OnShouldFilterAsset_Lambda([AssetReferenceFilter](const FAssetData& AssetData)
			{
				if (AssetReferenceFilter.IsValid())
				{
					 if (!AssetReferenceFilter->PassesFilter(AssetData))
					 {
						// filter out assets that can't be referenced due to to being in unrelated game feature plugins
						return true;
					 }
				}
				return false;
			}
			)
		.ObjectPath_Lambda([AnimNodeResult]()
			{
				if (FUAFAnimNodeData* AnimNodeData = AnimNodeResult->NodeData.GetMutablePtr())
				{
					if (IUAFAnimNodeDataHasAsset* HasAsset = AnimNodeData->GetInterface<IUAFAnimNodeDataHasAsset>())
					{
						if (UObject* Asset = HasAsset->GetAsset())
						{
							return Asset->GetPathName();
						}
					}
				}
				return FString();
			})
		.bOnlyRecognizeOnDragEnter(true)
		.OnObjectChanged_Lambda([TransactionObject, AnimNodeResult, ValueChanged](const FAssetData& AssetData)
		{
				// todo: we need an Asset->AnimNode struct factory to make the asset selector work
			// const FScopedTransaction Transaction(LOCTEXT("Edit Asset", "Edit Asset"));
			// TransactionObject->Modify(true);
			// UObject* Asset = AssetData.GetAsset();
			//
			// if (Asset)
			// {
			// 	// if the Asset type has changed, reset parameters to default for that type	
			// 	if (GraphChooser->Asset == nullptr || Asset->GetClass() != GraphChooser->Asset->GetClass())
			// 	{
			// 		GraphChooser->Parameters = FAnimGraphFactory::GetDefaultParamsForObject(Asset);
			// 	}
			// }
			// else
			// {
			// 	GraphChooser->Parameters.Reset();
			// }
			//
			// GraphChooser->Asset = Asset;
			// 	
			// ValueChanged.ExecuteIfBound();
			// TransactionObject->PostEditChange();
	});
}

void RegisterChooserAnimNodeWidgets()
{
	UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterWidgetCreator(Chooser::FAnimNodeResult::StaticStruct(), CreateUAFAnimNodeWidget);
}
	
}

#undef LOCTEXT_NAMESPACE
