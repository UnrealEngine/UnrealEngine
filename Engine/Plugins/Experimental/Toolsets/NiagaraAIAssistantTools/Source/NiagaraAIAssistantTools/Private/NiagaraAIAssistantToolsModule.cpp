// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraAIAssistantToolsModule.h"
#include "Misc/CoreDelegates.h"

#include "NiagaraAIAssistantTools_Info.h"
#include "NiagaraAIAssistantTools_Component.h"
#include "NiagaraAIAssistantTools_Blueprint.h"
#include "NiagaraAIAssistantTools_System.h"
#include "NiagaraAIAssistantToolsetJsonConverters.h"

#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

#define LOCTEXT_NAMESPACE "FNiagaraAIAssistantToolsModule"

void FNiagaraAIAssistantToolsModule::StartupModule()
{
 	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(this, &FNiagaraAIAssistantToolsModule::OnAllModuleLoadingPhasesComplete);
 	FCoreDelegates::OnPreExit.AddRaw(this, &FNiagaraAIAssistantToolsModule::OnPreExit);

	RegisterToolsets();
}

void FNiagaraAIAssistantToolsModule::ShutdownModule()
{
 	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
 	FCoreDelegates::OnPreExit.RemoveAll(this);

	UnregisterToolsets();
}

void FNiagaraAIAssistantToolsModule::OnAllModuleLoadingPhasesComplete()
{
	RegisterToolsets();
}

void FNiagaraAIAssistantToolsModule::OnPreExit()
{
	UnregisterToolsets();
}

void FNiagaraAIAssistantToolsModule::RegisterToolsets()
{
	if(!bToolsetsRegistered)
	{
		auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get();
		if (ToolsetRegistrySubsystem.HasError())
		{
			return;
		}

		bToolsetsRegistered = true;
		UToolsetRegistry::RegisterToolsetClass(UNiagaraAIAssistantToolset_Info::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UNiagaraAIAssistantToolset_Component::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UNiagaraAIAssistantToolset_Blueprint::StaticClass());
		UToolsetRegistry::RegisterToolsetClass(UNiagaraAIAssistantToolset_System::StaticClass());

		InstancedValueConverter = MakeShared<FToolsetNiagaraInstancedValueConverter>();
		ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.RegisterConverter(InstancedValueConverter);

		TypeDefConverter = MakeShared<FToolsetNiagaraTypeDefinitionConverter>();
		ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.RegisterConverter(TypeDefConverter);
	}
}

void FNiagaraAIAssistantToolsModule::UnregisterToolsets()
{
	if(bToolsetsRegistered)
	{
		bToolsetsRegistered = false;
		UToolsetRegistry::UnregisterToolsetClass(UNiagaraAIAssistantToolset_Info::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UNiagaraAIAssistantToolset_Component::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UNiagaraAIAssistantToolset_Blueprint::StaticClass());
		UToolsetRegistry::UnregisterToolsetClass(UNiagaraAIAssistantToolset_System::StaticClass());

		auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get();
		if (ToolsetRegistrySubsystem.HasError())
		{
			//Exit. We can unregister our converters if the subsystem no longer exists.
			return;
		}

		if (InstancedValueConverter)
		{
			ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.UnregisterConverter(InstancedValueConverter);
		}
		InstancedValueConverter = nullptr;

		if (TypeDefConverter)
		{
			ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.UnregisterConverter(TypeDefConverter);
		}
		TypeDefConverter = nullptr;
	}
}

//////////////////////////////////////////////////////////////////////////

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FNiagaraAIAssistantToolsModule, NiagaraAIAssistantTools)
