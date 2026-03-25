// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolModule.h"
#include "IModelContextProtocolResourceProvider.h"
#include "IModelContextProtocolTool.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolToolLibrary.h"

#include "HAL/IConsoleManager.h"

#if WITH_EDITOR
#include "KismetCompilerModule.h"
#endif // WITH_EDITOR

namespace UE::ModelContextProtocol::Private
{
	static constexpr const TCHAR* ModuleName = TEXT("ModelContextProtocol");
}

IMPLEMENT_MODULE(FModelContextProtocolModule, ModelContextProtocol);

namespace UE::ModelContextProtocol::Private
{
	FAutoConsoleCommand CommandRefreshTools = FAutoConsoleCommand(
		TEXT("ModelContextProtocol.RefreshTools"),
		TEXT("Rebuild tools list, releasing any cached schemas etc"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			IModelContextProtocolModule::GetChecked().RefreshTools();
		}),
		ECVF_Cheat);
}

IModelContextProtocolModule* IModelContextProtocolModule::Get()
{
	return FModuleManager::GetModulePtr<IModelContextProtocolModule>(UE::ModelContextProtocol::Private::ModuleName);
}

IModelContextProtocolModule& IModelContextProtocolModule::GetChecked()
{
	return FModuleManager::LoadModuleChecked<IModelContextProtocolModule>(UE::ModelContextProtocol::Private::ModuleName);
}

const TArray<TSharedRef<IModelContextProtocolTool>>& FModelContextProtocolModule::GetTools() const
{
	return Tools;
}

void FModelContextProtocolModule::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (const TSharedRef<IModelContextProtocolTool>& Tool : Tools)
	{
		Tool->AddReferencedObjects(Collector);
	}
}

FString FModelContextProtocolModule::GetReferencerName() const
{
	return TEXT("FModelContextProtocolModule");
}

TSharedPtr<IModelContextProtocolTool> FModelContextProtocolModule::FindTool(const FString& ToolName) const
{
	const TSharedRef<IModelContextProtocolTool>* Tool = Tools.FindByPredicate(
		[&ToolName](const TSharedPtr<IModelContextProtocolTool>& Tool)
			{
				return Tool->GetName().Equals(ToolName, ESearchCase::IgnoreCase);
			});
	return Tool ? *Tool : TSharedPtr<IModelContextProtocolTool>();
}

bool FModelContextProtocolModule::AddTool(const TSharedRef<IModelContextProtocolTool>& Tool)
{
	if (FindTool(Tool->GetName()) != nullptr)
	{
		UE_LOG(LogModelContextProtocol, Warning, TEXT("A ModelContextProtocol tool named \"%s\" is already registered. All tool names must be globally unique"), *Tool->GetName());
		return false;
	}
	
	Tools.Add(Tool);

	return true;
}

bool FModelContextProtocolModule::RemoveTool(const TSharedRef<IModelContextProtocolTool>& Tool)
{
	return Tools.RemoveSingleSwap(Tool) > 0;
}

void FModelContextProtocolModule::RefreshTools()
{
	Tools.Reset();
	OnRefreshToolsDelegate.Broadcast();
}

const TArray<TSharedRef<IModelContextProtocolResourceProvider>>& FModelContextProtocolModule::GetResourceProviders() const
{
	return ResourceProviders;
}

void FModelContextProtocolModule::AddResourceProvider(const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider)
{
	ResourceProviders.AddUnique(ResourceProvider);
}

bool FModelContextProtocolModule::RemoveResourceProvider(const TSharedRef<IModelContextProtocolResourceProvider>& ResourceProvider)
{
	return ResourceProviders.RemoveSingleSwap(ResourceProvider) > 0;
}

void FModelContextProtocolModule::StartupModule()
{
	check(Tools.IsEmpty());
	check(ResourceProviders.IsEmpty());
#if WITH_EDITOR
	IKismetCompilerInterface& KismetCompilerModule = FModuleManager::LoadModuleChecked<IKismetCompilerInterface>("KismetCompiler");
	KismetCompilerModule.OverrideBPTypeForClass(UModelContextProtocolToolLibrary::StaticClass(), UModelContextProtocolToolLibraryBlueprint::StaticClass());
#endif // WITH_EDITOR
}

void FModelContextProtocolModule::ShutdownModule()
{
	Tools.Reset();
	ResourceProviders.Reset();
}
