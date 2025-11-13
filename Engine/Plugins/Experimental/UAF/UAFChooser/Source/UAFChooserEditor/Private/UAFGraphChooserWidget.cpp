// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFGraphChooserWidget.h"
#include "CoreMinimal.h"
#include "DetailCategoryBuilder.h"
#include "IObjectChooser.h"
#include "PropertyCustomizationHelpers.h"
#include "ScopedTransaction.h"
#include "Modules/ModuleManager.h"
#include "ObjectChooserWidgetFactories.h"
#include "ObjectChooser_UAFGraph.h"
#include "Editor/EditorEngine.h"
#include "Editor.h"
#include "Factory/AnimGraphFactory.h"

#define LOCTEXT_NAMESPACE "UAFGraphChooserWidget"

namespace UE::UAF::ChooserEditor
{
	TSharedRef<SWidget> CreateUAFGraphWidget(bool bReadOnly, UObject* TransactionObject, void* Value, UClass* ResultBaseClass,  UE::ChooserEditor::FChooserWidgetValueChanged ValueChanged)
	{
		FUAFGraphChooser* GraphChooser = static_cast<FUAFGraphChooser*>(Value);
	 
		UObject* Asset = GraphChooser->Asset;
		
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
					
					if (UClass* Class = AssetData.GetClass())
					{
						return !UE::UAF::FAnimGraphFactory::GetRegisteredClasses().Contains(Class);
					}
					return true;
				}
				)
			.ObjectPath_Lambda([GraphChooser](){ return GraphChooser->Asset ? GraphChooser->Asset.GetPath() : "";})
			.bOnlyRecognizeOnDragEnter(true)
			.OnObjectChanged_Lambda([TransactionObject, GraphChooser, ValueChanged](const FAssetData& AssetData)
			{
				const FScopedTransaction Transaction(LOCTEXT("Edit Asset", "Edit Asset"));
				TransactionObject->Modify(true);
				UObject* Asset = AssetData.GetAsset();

				if (Asset)
				{
					// if the Asset type has changed, reset parameters to default for that type	
					if (GraphChooser->Asset == nullptr || Asset->GetClass() != GraphChooser->Asset->GetClass())
					{
						GraphChooser->Parameters = UE::UAF::FAnimGraphFactory::GetDefaultParamsForObject(Asset);
					}
				}
				else
				{
					GraphChooser->Parameters.Reset();
				}

				GraphChooser->Asset = Asset;
					
				ValueChanged.ExecuteIfBound();
			});
	}
	
	void RegisterChooserWidgets()
	{
		UE::ChooserEditor::FObjectChooserWidgetFactories::RegisterWidgetCreator(FUAFGraphChooser::StaticStruct(), CreateUAFGraphWidget);
	}
}

#undef LOCTEXT_NAMESPACE
