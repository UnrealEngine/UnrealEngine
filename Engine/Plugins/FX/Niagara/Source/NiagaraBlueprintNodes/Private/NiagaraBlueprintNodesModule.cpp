// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "BlueprintActionDatabase.h"
#include "BlueprintEditorLibrary.h"

#include "K2Node_DataChannel_WithContext.h"

#include "NiagaraBlueprintNodesDetails.h"

#include "PropertyEditorModule.h"

class FNiagaraBlueprintNodesModule : public IModuleInterface
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:

	/** Callback for changes to other modules. Allows us to refresh certain things to reflect new types or changes etc. */
	void OnModulesChanged(FName Module, EModuleChangeReason Reason);

	/** In response to certain events like modules being loaded, we must ensure our BP actions are properly setup. */
	void UpdateBPHooks();

	FDelegateHandle OnModulesChangedHandle;

	/** Set of struts with custom BP nodes/logic that require a refresh of the BP action DB. */
	TSet<TWeakObjectPtr<UScriptStruct>> InitializedCustomBPStructs;
};


void FNiagaraBlueprintNodesModule::StartupModule()
{
	OnModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(this, &FNiagaraBlueprintNodesModule::OnModulesChanged);

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

 	PropertyModule.RegisterCustomClassLayout(
 		UK2Node_DataChannelAccessContextOperation::StaticClass()->GetFName(),
 		FOnGetDetailCustomizationInstance::CreateStatic(&FNDCAccessContextOperationNodeDetailsDetails::MakeInstance));
		
		
	UpdateBPHooks();
}

void FNiagaraBlueprintNodesModule::ShutdownModule()
{
	FModuleManager::Get().OnModulesChanged().Remove(OnModulesChangedHandle);
}

void FNiagaraBlueprintNodesModule::OnModulesChanged(FName Module, EModuleChangeReason Reason)
{
	//Refresh any BP actions to accommodate newly loaded classes.
	if (Reason == EModuleChangeReason::ModuleLoaded)
	{
		UpdateBPHooks();
	}
}

void FNiagaraBlueprintNodesModule::UpdateBPHooks()
{
	if (FModuleManager::Get().IsModuleLoaded(TEXT("Kismet")) && !IsRunningCommandlet())
	{
		for(auto It = InitializedCustomBPStructs.CreateIterator(); It; ++It)
		{
			if(It->IsValid() == false)
			{
				It.RemoveCurrent();
			}
		}

		//Disable all make/break nodes for NDC Context classes
		bool bRefresh = false;
		for (TObjectIterator<UScriptStruct> It; It; ++It)
		{
			UScriptStruct* Struct = *It;
			if (Struct->IsChildOf(FNDCAccessContextBase::StaticStruct()))
			{
				if(InitializedCustomBPStructs.Contains(Struct) == false)
				{
					bRefresh = true;	
					InitializedCustomBPStructs.Add(Struct);
				}		
			}
		}
		
		if(bRefresh)
		{
			FBlueprintActionDatabase& ActionDB = FBlueprintActionDatabase::Get();
			ActionDB.RefreshClassActions(UK2Node_DataChannelAccessContextOperation::StaticClass());
			ActionDB.RefreshClassActions(UK2Node_DataChannelAccessContext_Make::StaticClass());
			ActionDB.RefreshClassActions(UK2Node_DataChannelAccessContext_GetMembers::StaticClass());
			ActionDB.RefreshClassActions(UK2Node_DataChannelAccessContext_SetMembers::StaticClass());
			UBlueprintEditorLibrary::RefreshAllOpenBlueprintEditors();
		}
	}
}


IMPLEMENT_MODULE(FNiagaraBlueprintNodesModule, NiagaraBlueprintNodes);