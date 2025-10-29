// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextUncookedOnlyModule.h"

#include "AnimNextAssetWorkspaceAssetUserData.h"
#include "AnimNextRigVMAssetEditorData.h"
#include "UncookedOnlyUtils.h"
#include "Engine/Blueprint.h"
#include "Modules/ModuleManager.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "MessageLogModule.h"
#include "Variables/UniversalObjectLocatorBindingType.h"

#define LOCTEXT_NAMESPACE "AnimNextUncookedOnlyModule"

namespace UE::UAF::UncookedOnly
{

void FModule::StartupModule()
{
	RegisterVariableBindingType("/Script/UAFUncookedOnly.AnimNextUniversalObjectLocatorBindingData", MakeShared<FUniversalObjectLocatorBindingType>());

	// Register the compilation log (hidden from the main log set, it is displayed in the workspace editor)
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	FMessageLogInitializationOptions LogInitOptions;
	LogInitOptions.bShowInLogWindow = false;
	LogInitOptions.MaxPageCount = 10;
	MessageLogModule.RegisterLogListing("AnimNextCompilerResults", LOCTEXT("CompilerResults", "UAF Compiler Results"), LogInitOptions);
}

void FModule::ShutdownModule()
{
	if(FMessageLogModule* MessageLogModule = FModuleManager::GetModulePtr<FMessageLogModule>("MessageLog"))
	{
		MessageLogModule->UnregisterLogListing("AnimNextCompilerResults");
	}

	UnregisterVariableBindingType("/Script/UAFUncookedOnly.AnimNextUniversalObjectLocatorBindingData");
}

void FModule::RegisterVariableBindingType(FName InStructName, TSharedPtr<IVariableBindingType> InType)
{
	VariableBindingTypes.Add(InStructName, InType);
}

void FModule::UnregisterVariableBindingType(FName InStructName)
{
	VariableBindingTypes.Remove(InStructName);
}

TSharedPtr<IVariableBindingType> FModule::FindVariableBindingType(const UScriptStruct* InStruct) const
{
	return VariableBindingTypes.FindRef(*InStruct->GetPathName());
}

FGuid FModule::GetVariableGuidByName(const FName InName, const UObject* InObject) const
{
	FGuid Guid;

	if (InObject)
	{
		const_cast<UObject*>(InObject)->ConditionalPreload();
		const_cast<UObject*>(InObject)->ConditionalPostLoad();
		
		auto GetGuidFromEditorData = [InName, &Guid](const UAnimNextRigVMAssetEditorData* EditorData)
		{
			if (UAnimNextVariableEntry* VariableEntry = Cast<UAnimNextVariableEntry>(EditorData->FindEntry(InName)))
			{
				Guid = VariableEntry->GetGuid();
			}
		};
	
		if (const UAnimNextRigVMAsset* Asset = Cast<UAnimNextRigVMAsset>(InObject))
		{
			GetGuidFromEditorData(FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset));
		}
		else if (const UAnimNextRigVMAssetEditorData* EditorData = Cast<UAnimNextRigVMAssetEditorData>(InObject))
		{
			GetGuidFromEditorData(EditorData);
		}
		else if (const UScriptStruct* Struct = Cast<UScriptStruct>(InObject))
		{
			const FName RedirectedName = FProperty::FindRedirectedPropertyName(Struct, InName);	
			if (const FProperty* FoundProperty = Struct->FindPropertyByName(RedirectedName != NAME_None ? RedirectedName : InName))
			{
				Guid = FUtils::GenerateScriptStructPropertyGUID(FoundProperty);
			}
		}
	}
	
	
	return Guid;
}

FName FModule::GetVariableNameByGuid(const FGuid InGuid, const UObject* InObject) const
{
	auto GetNameFromEditorData = [InGuid](const UAnimNextRigVMAssetEditorData* EditorData)-> FName
	{
		const UAnimNextVariableEntry* Entry = nullptr;
		EditorData->ForEachEntryOfType<UAnimNextVariableEntry>([InGuid, &Entry](const UAnimNextVariableEntry* VariableEntry)
			{
				if (VariableEntry->GetGuid() == InGuid)
				{
					Entry = VariableEntry;
					return false;
				}
				
				return true;
			});
		
		return Entry ? Entry->GetVariableName() : NAME_None;
	};
	
	
	if (InObject)
	{
		const_cast<UObject*>(InObject)->ConditionalPreload();
		const_cast<UObject*>(InObject)->ConditionalPostLoad();
	
		if (const UAnimNextRigVMAsset* Asset = Cast<UAnimNextRigVMAsset>(InObject))
		{
			return GetNameFromEditorData(FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset));
		}
		else if (const UAnimNextRigVMAssetEditorData* EditorData = Cast<UAnimNextRigVMAssetEditorData>(InObject))
		{
			return GetNameFromEditorData(EditorData);
		}
		else if (const UScriptStruct* Struct = Cast<UScriptStruct>(InObject))
		{
			// Optimize using caching map?
			for (TFieldIterator<FProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
			{
				const FGuid PropertyGuid = FUtils::GenerateScriptStructPropertyGUID(*PropertyIt);
				if (PropertyGuid == InGuid)
				{
					return PropertyIt->GetFName();
				}
			}
		}
	}
	
	return NAME_None;
}

}

#undef LOCTEXT_NAMESPACE 

IMPLEMENT_MODULE(UE::UAF::UncookedOnly::FModule, UAFUncookedOnly);
