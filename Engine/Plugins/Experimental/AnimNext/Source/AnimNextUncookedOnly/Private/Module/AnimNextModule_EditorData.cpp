// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/AnimNextModule_EditorData.h"

#include "ExternalPackageHelper.h"
#include "UncookedOnlyUtils.h"
#include "Module/AnimNextModule.h"
#include "Entries/AnimNextEventGraphEntry.h"
#include "Entries/AnimNextDataInterfaceEntry.h"
#include "Entries/AnimNextVariableEntry.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/LinkerLoad.h"
#include "Variables/AnimNextUniversalObjectLocatorBindingData.h"

void UAnimNextModule_EditorData::RecompileVM()
{
	Super::RecompileVM();

	if (bIsCompiling)
	{
		return;
	}

#if WITH_EDITOR
	if(!bSuspendCompilationNotifications)
	{
		UAnimNextModule::OnModuleCompiled().Broadcast(UE::AnimNext::UncookedOnly::FUtils::GetAsset<UAnimNextModule>(this));
	}
#endif
}

TConstArrayView<TSubclassOf<UAnimNextRigVMAssetEntry>> UAnimNextModule_EditorData::GetEntryClasses() const
{
	static const TSubclassOf<UAnimNextRigVMAssetEntry> Classes[] =
	{
		UAnimNextEventGraphEntry::StaticClass(),
		UAnimNextVariableEntry::StaticClass(),
		UAnimNextDataInterfaceEntry::StaticClass(),
	};
	
	return Classes;
}

void UAnimNextModule_EditorData::GetProgrammaticGraphs(const FRigVMCompileSettings& InSettings, TArray<URigVMGraph*>& OutGraphs)
{
	using namespace UE::AnimNext::UncookedOnly;

	FUtils::CompileVariableBindings(InSettings, FUtils::GetAsset<UAnimNextModule>(this), OutGraphs);
}

void UAnimNextModule_EditorData::CustomizeNewAssetEntry(UAnimNextRigVMAssetEntry* InNewEntry) const
{
	Super::CustomizeNewAssetEntry(InNewEntry);
	
	UAnimNextVariableEntry* VariableEntry = Cast<UAnimNextVariableEntry>(InNewEntry);
	if(VariableEntry == nullptr)
	{
		return;
	}

	VariableEntry->SetBindingType(FAnimNextUniversalObjectLocatorBindingData::StaticStruct(), false);
}