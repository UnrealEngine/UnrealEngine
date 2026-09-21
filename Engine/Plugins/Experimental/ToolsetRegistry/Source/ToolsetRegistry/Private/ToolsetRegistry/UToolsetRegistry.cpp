// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Async/Future.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Variant.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetManifestPaths.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"

#if WITH_METADATA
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

	// Registration only. Registering against an interface costs the compile-time check
	// TSubclassOf<UToolsetDefinition> used to give, so the diagnostic has to name both halves
	// for the failure to be actionable.
	static bool IsToolsetClass(const UClass* InClass, const TCHAR* Verb)
	{
		if (!InClass->ImplementsInterface(UToolsetProvider::StaticClass()))
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Cannot %ls '%ls': it does not implement IToolsetProvider. Derive from "
				"UToolsetDefinition, or add IToolsetProvider to the class's base list.",
				Verb, *InClass->GetPathName());
			return false;
		}

		// A Blueprint can declare the interface without supplying the C++ half, which satisfies
		// ImplementsInterface while leaving nothing for the registry to dispatch on.
		if (Cast<IToolsetProvider>(InClass->GetDefaultObject()) == nullptr)
		{
			UE_LOGF(LogToolsetRegistry, Error,
				"Cannot %ls '%ls': it declares IToolsetProvider in Blueprint only. Derive from "
				"UToolsetDefinition, or from a C++ class that implements the interface.",
				Verb, *InClass->GetPathName());
			return false;
		}

		return true;
	}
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

void UToolsetRegistry::RegisterToolsetClass(TSubclassOf<UObject> InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOGF(LogToolsetRegistry, Error, "Cannot register null toolset class");
		return;
	}

	if (!UE::ToolsetRegistry::Private::IsToolsetClass(InToolsetClass, TEXT("register")))
	{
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

#if WITH_METADATA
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

	Entry = BakeEntryForToolsetClass(InToolsetClass);
#else
	// Cooked non-editor: UFunction metadata is stripped, use the pre-baked manifest.
	const FString PackageName = InToolsetClass->GetPackage()->GetName();
	const FName PluginName = UE::ToolsetRegistry::GetOwningPluginNameForClass(InToolsetClass.Get());
	if (PluginName.IsNone())
	{
		UE_LOGF(LogToolsetRegistry, Warning,
			"Cannot register Toolset %ls: %ls is not owned by any /Script/ module in an enabled plugin",
			*ToolsetName, *PackageName);
		return;
	}
	const FString ManifestObjectPath = UE::ToolsetRegistry::GetCookedManifestObjectPath(PluginName);
	UToolsetRegistryManifest* Manifest = LoadObject<UToolsetRegistryManifest>(nullptr, *ManifestObjectPath);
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
	UE::ToolsetRegistry::FilterEntryToRuntimeCallable(Entry, ToolsetName);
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

void UToolsetRegistry::UnregisterToolsetClass(TSubclassOf<UObject> InToolsetClass)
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

	// Deliberately not gated on IsToolsetClass: a class that registered and later stopped
	// satisfying it, as happens while a class is torn down, would otherwise be stuck in the
	// registry with no way out. An unrecognised name simply finds nothing below.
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

bool UToolsetRegistry::IsToolsetClassRegistered(TSubclassOf<UObject> InToolsetClass)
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

UAsyncFunctionResultString* UToolsetRegistry::ExecuteTool(
	const FString& ToolsetName, const FString& ToolName, const FString& JsonInput,
	UAsyncFunctionResult* ParentCall)
{
	TStrongObjectPtr<UAsyncFunctionResultString> AsyncResult =
		TStrongObjectPtr(NewObject<UAsyncFunctionResultString>());

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		AsyncResult->SetError(TEXT("ToolsetRegistry unavailable"));
		return AsyncResult.Get();
	}

	// This tool call entry point never mints a context of its own as it is called from within 
	// another tool call; and is therefore attributed to, and stopped with, the parent tool call.
	// This function needs to be callable via reflection, so it cannot be passed non-UObject
	// parameters. Therefore, the context is passed in via the parent's UAsyncFunctionResult, which
	// is a UObject.
	TOptional<UE::ToolsetRegistry::FToolCallContext> MaybeContext;
	if (const UE::ToolsetRegistry::FToolCallContext* ParentContext =
			ParentCall ? ParentCall->GetToolCallContext() : nullptr)
	{
		MaybeContext.Emplace(*ParentContext);
	}
	// Installed on the returned handle too, so a caller polling it sees what the tool sees.
	AsyncResult->SetToolCallContext(MaybeContext);

	FToolDescriptor ToolDescriptor;
	ToolDescriptor.ToolsetName = ToolsetName;
	ToolDescriptor.ToolName = ToolName;
	const UE::ToolsetRegistry::FToolCallContext Context =
		MaybeContext.Get(UE::ToolsetRegistry::FToolCallContext());
	Registry->ExecuteTool(ToolDescriptor, JsonInput, Context).Next(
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

FString UToolsetRegistry::GetToolsetJsonSchema(TSubclassOf<UObject> InToolsetClass)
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
	return Toolset->GetJsonSchema().ToJsonString();
}

FString UToolsetRegistry::GetAllToolsetJsonSchemas()
{
	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return FString();
	}
	return UE::ToolsetRegistry::ToJsonArrayString(Registry->GetToolsetJsonSchemas());
}

namespace UE::ToolsetRegistry
{
	namespace
	{
		TFunction<void(FName)>& GetEnableCookedRuntimeSupportCallback()
		{
			static TFunction<void(FName)> Callback;
			return Callback;
		}

#if WITH_EDITOR
		// Plugins that opted in before the editor module installed its callback. Drained on callback install.
		TSet<FName>& GetPendingRuntimeEnabledPlugins()
		{
			static TSet<FName> Pending;
			return Pending;
		}
#endif
	}

	void SetEnableCookedRuntimeSupportCallback(TFunction<void(FName)> Callback)
	{
		TFunction<void(FName)>& Slot = GetEnableCookedRuntimeSupportCallback();
		Slot = MoveTemp(Callback);
#if WITH_EDITOR
		if (!Slot)
		{
			return;
		}
		// Drain to locals: the callback can load modules that call EnableCookedRuntimeSupport
		// re-entrantly, so we can't iterate the static set nor rely on Slot staying alive.
		TSet<FName> ToReplay = MoveTemp(GetPendingRuntimeEnabledPlugins());
		TFunction<void(FName)> LocalCallback = Slot;
		for (const FName& PluginName : ToReplay)
		{
			LocalCallback(PluginName);
		}
#endif
	}
}

void UToolsetRegistry::EnableCookedRuntimeSupport(FName PluginName)
{
	// Copy the slot before invoking: the callback can load modules whose StartupModules
	// reassign the slot, which would destroy the TFunction we're mid-invocation of.
	TFunction<void(FName)> LocalCallback = UE::ToolsetRegistry::GetEnableCookedRuntimeSupportCallback();
	if (LocalCallback)
	{
		LocalCallback(PluginName);
	}
#if WITH_EDITOR
	else
	{
		UE::ToolsetRegistry::GetPendingRuntimeEnabledPlugins().Add(PluginName);
	}
#endif
}
