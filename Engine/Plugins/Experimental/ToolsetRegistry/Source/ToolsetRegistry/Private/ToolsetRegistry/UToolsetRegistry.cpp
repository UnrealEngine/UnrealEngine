// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Async/Future.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "ToolsetRegistry/ToolCallAsyncResultString.h"

#if WITH_EDITOR
using UE::ToolsetRegistry::BakeEntryForToolsetClass;
#endif
using UE::ToolsetRegistry::FFunctionLibraryToolset;
using UE::ToolsetRegistry::FToolDescriptor;
using UE::ToolsetRegistry::FToolset;
using UE::ToolsetRegistry::FToolsetRegistry;

namespace UE::ToolsetRegistry::Private
{
	// Any of these on a UFUNCTION means the BP VM wants to route the call somewhere other
	// than Local -- which UToolsetRegistry cannot support since it's process-local with no
	// owning actor for RPC dispatch.
	static constexpr EFunctionFlags NetworkingFunctionFlags = static_cast<EFunctionFlags>(
		FUNC_NetFuncFlags | FUNC_BlueprintAuthorityOnly | FUNC_BlueprintCosmetic
		| FUNC_NetRequest | FUNC_NetResponse);
}

UToolsetRegistry::UToolsetRegistry(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	for (TFieldIterator<UFunction> It(GetClass(), EFieldIterationFlags::None); It; ++It)
	{
		ensureAlwaysMsgf(!It->HasAnyFunctionFlags(UE::ToolsetRegistry::Private::NetworkingFunctionFlags),
			TEXT("UToolsetRegistry::%ls carries a networking function flag (Server/Client/NetMulticast/etc.). "
				 "UToolsetRegistry is a process-local utility with no owning actor to route RPCs through -- "
				 "drop the flag or move the function to a networked class."),
			*It->GetName());
	}
}

int32 UToolsetRegistry::GetFunctionCallspace(UFunction* /*Function*/, FFrame* /*Stack*/)
{
	return FunctionCallspace::Local;
}

bool UToolsetRegistry::IsAvailable()
{
	return FToolsetRegistry::Get() != nullptr;
}

void UToolsetRegistry::RegisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOGF(LogToolsetRegistry, Error, "Cannot register null toolset class");
		return;
	}

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		UE_LOGF(LogToolsetRegistry, Error, "ToolsetRegistry unavailable");
		return;
	}

	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InToolsetClass);
	FToolsetManifestEntry Entry;

#if WITH_EDITOR
	// When GIsEditor is false, python toolsets do not work.
	// There is a current design decision (bug?) that meta data on renamed objects is orphaned when GIsEditor is false
	// This means python toolsets do not work (meta data is lost). From what I can tell, this is intentional since it's not really a supported path (-game and very specific commandlets)
	// As such, the easiest thing to do is just return here silently. Otherwise we get a ton of warning spam about missing meta data.
	// The other option is to remove the GIsEditor check in Engine/Source/Runtime/CoreUObject/Private/UObject/MetaData.cpp : FMetaDataUtilities::FMoveMetadataHelperContext (but this seems risky)
	static const FName PythonGeneratedClassName(TEXT("PythonGeneratedClass"));
	if (!GIsEditor && InToolsetClass->GetClass()->GetFName() == PythonGeneratedClassName)
	{
		return;
	}

	// Editor: bake the entry live from the class's UFunction metadata.
	Entry = BakeEntryForToolsetClass(InToolsetClass);
#else
	// Cooked: UFunction metadata is stripped, so look up the pre-baked entry from the
	// UToolsetRegistryManifest that ships under the owning plugin's content dir.
	const FString PackageName = InToolsetClass->GetPackage()->GetName();
	static const FString ScriptPrefix(TEXT("/Script/"));
	if (!PackageName.StartsWith(ScriptPrefix))
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot register Toolset %ls: class package %ls is not a /Script/ module",
			*ToolsetName, *PackageName);
		return;
	}
	const FName ModuleName(*PackageName.RightChop(ScriptPrefix.Len()));
	TSharedPtr<IPlugin> Plugin;
	for (const TSharedRef<IPlugin>& Candidate : IPluginManager::Get().GetEnabledPlugins())
	{
		if (Candidate->GetDescriptor().Modules.ContainsByPredicate(
			[ModuleName](const FModuleDescriptor& Module) { return Module.Name == ModuleName; }))
		{
			Plugin = Candidate;
			break;
		}
	}
	if (!Plugin.IsValid())
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot register Toolset %ls: module %ls is not owned by any plugin",
			*ToolsetName, *ModuleName.ToString());
		return;
	}
	const FString ManifestObjectPath =
		UE::ToolsetRegistry::GetCookedManifestObjectPath(FName(*Plugin->GetName()));
	UToolsetRegistryManifest* Manifest =
		LoadObject<UToolsetRegistryManifest>(nullptr, *ManifestObjectPath);
	if (!Manifest)
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot register Toolset %ls: no baked manifest at %ls",
			*ToolsetName, *ManifestObjectPath);
		return;
	}
	const FToolsetManifestEntry* EntryPtr = Manifest->Toolsets.Find(FName(*ToolsetName));
	if (!EntryPtr)
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot register Toolset %ls: no entry in baked manifest at %ls "
			"(is the toolset missing AIRuntimeCallable tools?)",
			*ToolsetName, *ManifestObjectPath);
		return;
	}
	// Copy: the manifest UAsset is shared and may be re-consulted (e.g. re-registration
	// after unregister). Copies of FToolsetManifestEntry are cheap-ish and correct.
	Entry = *EntryPtr;
#endif

	if (Entry.Tools.IsEmpty())
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Unable to register Toolset %ls: invalid tool list", *ToolsetName);
		return;
	}

	TSharedPtr<FFunctionLibraryToolset> Toolset =
		MakeShared<FFunctionLibraryToolset>(MoveTemp(Entry));

	if (Registry->RegisterToolset(Toolset))
	{
		UE_LOGF(LogToolsetRegistry, Display, "Registering Toolset %ls", *ToolsetName);
	}
	else
	{
		UE_LOGF(LogToolsetRegistry, Warning, "Unable to register Toolset %ls", *ToolsetName);
	}
}

void UToolsetRegistry::UnregisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!UObjectInitialized())
	{
		return;
	}

	if (!InToolsetClass)
	{
		UE_LOGF(LogToolsetRegistry, Warning, "Attempting to unregister null toolset class");
		return;
	}

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return;
	}

	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InToolsetClass);
	if (TSharedPtr<FToolset> Handler = Registry->Find(ToolsetName))
	{
		UE_LOGF(LogToolsetRegistry, Display, "Unregistering Toolset %ls", *ToolsetName);
		Registry->UnregisterToolset(Handler);
	}
}

bool UToolsetRegistry::IsToolsetClassRegistered(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		return false;
	}

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return false;
	}

	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InToolsetClass);
	return Registry->Find(ToolsetName) != nullptr;
}

bool UToolsetRegistry::IsToolsetRegistered(const FString& InToolsetName)
{
	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return false;
	}
	return Registry->Find(InToolsetName) != nullptr;
}

UToolCallAsyncResultString* UToolsetRegistry::ExecuteTool(
	const FString& ToolsetName, const FString& ToolName, const FString& JsonInput)
{
	TStrongObjectPtr<UToolCallAsyncResultString> AsyncResult =
		TStrongObjectPtr(NewObject<UToolCallAsyncResultString>());

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		AsyncResult->SetError(TEXT("ToolsetRegistry unavailable"));
		return AsyncResult.Get();
	}

	FToolDescriptor ToolDescriptor;
	ToolDescriptor.ToolsetName = ToolsetName;
	ToolDescriptor.ToolName = ToolName;
	Registry->ExecuteTool(ToolDescriptor, JsonInput).Next(
		[AsyncResult](TValueOrError<FString, FString>&& ToolResult) -> void
		{
			if (ToolResult.HasError())
			{
				AsyncResult->SetError(ToolResult.StealError());
			}
			else
			{
				AsyncResult->SetValue(ToolResult.StealValue());
			}
		});
	return AsyncResult.Get();
}

FString UToolsetRegistry::GetToolsetJsonSchema(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOGF(LogToolsetRegistry, Warning, "Attempting to get schema of null toolset class");
		return FString();
	}
	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return FString();
	}
	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InToolsetClass);
	TSharedPtr<FToolset> Toolset = Registry->Find(ToolsetName);
	if (!Toolset)
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot get schema for toolset %ls: not registered", *ToolsetName);
		return FString();
	}
	return Toolset->GetJsonSchema();
}

FString UToolsetRegistry::GetAllToolsetJsonSchemas()
{
	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return FString();
	}
	return Registry->GetToolsetJsonSchemas();
}

namespace UE::ToolsetRegistry
{
	namespace
	{
		// Installed by ToolsetRegistryEditor's StartupModule; empty in cooked builds where
		// the editor module never loads. EnableCookedRuntimeSupport fans through this.
		TFunction<void(FName)>& GetEnableCookedRuntimeSupportCallback()
		{
			static TFunction<void(FName)> Callback;
			return Callback;
		}
	}

	void SetEnableCookedRuntimeSupportCallback(TFunction<void(FName)> Callback)
	{
		GetEnableCookedRuntimeSupportCallback() = MoveTemp(Callback);
	}
}

void UToolsetRegistry::EnableCookedRuntimeSupport(FName PluginName)
{
	if (const TFunction<void(FName)>& Callback = UE::ToolsetRegistry::GetEnableCookedRuntimeSupportCallback())
	{
		Callback(PluginName);
	}
}
