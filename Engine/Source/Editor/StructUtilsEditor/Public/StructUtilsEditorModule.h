// Copyright Epic Games, Inc. All Rights Reserved.

#pragma  once

#include "Misc/NotNull.h"
#include "Modules/ModuleInterface.h"
#include "Kismet2/StructureEditorUtils.h"

#define UE_API STRUCTUTILSEDITOR_API

class FPropertyBagHierarchyViewModelPropertyEditorPolicy;
class IStructUtilsEditor;
struct FGraphPanelNodeFactory;
class UUserDefinedStruct;
class UPropertyBagHierarchyRoot;
class UPropertyBagHierarchyViewModel;
class IPropertyUtilities;
class FPropertyPath;

/**
* The public interface to this module
*/
class FStructUtilsEditorModule : public IModuleInterface, public FStructureEditorUtils::INotifyOnStructChanged
{
public:
	// Begin IModuleInterface
	UE_API virtual void StartupModule() override;
	UE_API virtual void ShutdownModule() override;

	/** Finds an existing or creates a new hierarchy view model for a given hierarchy root. */
	UE_API TNotNull<UPropertyBagHierarchyViewModel*> FindOrCreateHierarchyViewModel(
		UPropertyBagHierarchyRoot* InHierarchyRoot,
		UObject* InOwningObject,
		TSharedRef<FPropertyPath> InPropertyPath,
		TSharedRef<IPropertyUtilities> PropertyUtilities);

protected:

	// INotifyOnStructChanged
	UE_API virtual void PreChange(const class UUserDefinedStruct* Struct, FStructureEditorUtils::EStructureEditorChangeInfo Info) override;
	UE_API virtual void PostChange(const class UUserDefinedStruct* Struct, FStructureEditorUtils::EStructureEditorChangeInfo Info) override;
	// ~INotifyOnStructChanged

private:
	void OnPostGarbageCollect();

	/** View model lookup by hierarchy root. Both keys and values are weak — consumers hold strong refs to the values. */
	TMap<TWeakObjectPtr<UPropertyBagHierarchyRoot>, TWeakObjectPtr<UPropertyBagHierarchyViewModel>> HierarchyViewModelMap;
	
	TUniquePtr<FPropertyBagHierarchyViewModelPropertyEditorPolicy> HierarchyViewModelPropertyEditorPolicy;

	FDelegateHandle PostGarbageCollectHandle;
};

#undef UE_API
