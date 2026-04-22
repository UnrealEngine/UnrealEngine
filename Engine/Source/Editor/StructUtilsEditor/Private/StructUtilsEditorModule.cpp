// Copyright Epic Games, Inc. All Rights Reserved.

#include "StructUtilsEditorModule.h"
#include "CoreGlobals.h"
#include "GameFramework/Actor.h"
#include "HierarchyEditor/PropertyBagHierarchyViewModel.h"
#include "Modules/ModuleManager.h"
#include "PropertyBagDetails.h"
#include "PropertyEditorModule.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/InstancedStructContainer.h"
#include "StructUtils/UserDefinedStruct.h"
#include "StructUtilsDelegates.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

#define LOCTEXT_NAMESPACE "StructUtilsEditor"

IMPLEMENT_MODULE(FStructUtilsEditorModule, StructUtilsEditor)

namespace UE::StructUtilsEditor::Private
{
FName FInstancedStructTypeName;
FName FInstancedPropertyBagTypeName;
FName FInstancedStructArrayTypeName;
}

void FStructUtilsEditorModule::StartupModule()
{
	using namespace UE::StructUtilsEditor::Private;
	FInstancedStructTypeName = FInstancedStruct::StaticStruct()->GetFName();
	FInstancedPropertyBagTypeName = FInstancedPropertyBag::StaticStruct()->GetFName();
	FInstancedStructArrayTypeName = FInstancedStructArray::StaticStruct()->GetFName();

	// Register the details customizer
	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	PropertyModule.RegisterCustomPropertyTypeLayout(FInstancedStructTypeName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FInstancedStructDetails::MakeInstance));
	PropertyModule.RegisterCustomPropertyTypeLayout(FInstancedPropertyBagTypeName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FPropertyBagDetails::MakeInstance));
	PropertyModule.RegisterCustomPropertyTypeLayout(FInstancedStructArrayTypeName, FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FInstancedStructArrayDetails::MakeInstance));
	PropertyModule.NotifyCustomizationModuleChanged();
	
	HierarchyViewModelPropertyEditorPolicy = MakeUnique<FPropertyBagHierarchyViewModelPropertyEditorPolicy>();

	PostGarbageCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddRaw(this, &FStructUtilsEditorModule::OnPostGarbageCollect);
}

void FStructUtilsEditorModule::ShutdownModule()
{
	using namespace UE::StructUtilsEditor::Private;

	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostGarbageCollectHandle);
	HierarchyViewModelMap.Empty();

	HierarchyViewModelPropertyEditorPolicy.Reset();
	
	// Unregister the details customization
	if (FModuleManager::Get().IsModuleLoaded("PropertyEditor"))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInstancedStructTypeName);
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInstancedPropertyBagTypeName);
		PropertyModule.UnregisterCustomPropertyTypeLayout(FInstancedStructArrayTypeName);
		PropertyModule.NotifyCustomizationModuleChanged();
	}
}

TNotNull<UPropertyBagHierarchyViewModel*> FStructUtilsEditorModule::FindOrCreateHierarchyViewModel(
	UPropertyBagHierarchyRoot* InHierarchyRoot,
	UObject* InOwningObject,
	TSharedRef<FPropertyPath> InPropertyPath,
	TSharedRef<IPropertyUtilities> PropertyUtilities)
{
	// Look up existing
	if (TWeakObjectPtr<UPropertyBagHierarchyViewModel>* Existing = HierarchyViewModelMap.Find(InHierarchyRoot))
	{
		if (UPropertyBagHierarchyViewModel* ExistingVM = Existing->Get())
		{
			// Refresh property utilities so RebuildDetails works with the current details panel
			ExistingVM->SetPropertyUtilities(PropertyUtilities);
			return ExistingVM;
		}
	}

	// Create new - add to map BEFORE Initialize to prevent reentrancy.
	// Initialize() creates a PropertyRowGenerator which triggers a layout rebuild,
	// which re-enters FindOrCreateHierarchyViewModel. The map entry ensures the recursive call
	// finds the existing (not-yet-initialized) VM and returns it instead of creating another.
	UPropertyBagHierarchyViewModel* NewVM = NewObject<UPropertyBagHierarchyViewModel>(GetTransientPackage());
	HierarchyViewModelMap.Add(InHierarchyRoot, NewVM);
	NewVM->Initialize(InOwningObject, InPropertyPath);
	NewVM->SetPropertyUtilities(PropertyUtilities);
	return NewVM;
}

void FStructUtilsEditorModule::OnPostGarbageCollect()
{
	for (auto It = HierarchyViewModelMap.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid() || !It->Value.IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

void FStructUtilsEditorModule::PreChange(const UUserDefinedStruct* StructToReinstantiate, FStructureEditorUtils::EStructureEditorChangeInfo Info)
{
}

void FStructUtilsEditorModule::PostChange(const UUserDefinedStruct* StructToReinstantiate, FStructureEditorUtils::EStructureEditorChangeInfo Info)
{
	if (!StructToReinstantiate)
	{
		return;
	}

	if (UE::StructUtils::Delegates::OnUserDefinedStructReinstanced.IsBound())
	{
		UE::StructUtils::Delegates::OnUserDefinedStructReinstanced.Broadcast(*StructToReinstantiate);
	}
}

#undef LOCTEXT_NAMESPACE
