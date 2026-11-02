// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Async/Future.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Variant.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "UObject/UObjectGlobals.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/Toolset.h"
#include "AsyncFunctionResult/AsyncFunctionResultString.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"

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

void UToolsetRegistry::RegisterToolsetClass(TSubclassOf<UObject> InToolsetClass)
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

	TSharedPtr<FFunctionLibraryToolset> Toolset =
		FFunctionLibraryToolset::CreateForClass(InToolsetClass.Get());
	if (!Toolset)
	{
		return;
	}

	const FString ToolsetName = Toolset->GetToolsetName();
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
	using namespace UE::AsyncFunctionResult;

	FToolsetRegistry* Registry = FToolsetRegistry::Get();
	if (!Registry)
	{
		return MakeErrorResult<UAsyncFunctionResultString>(TEXT("ToolsetRegistry unavailable"));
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
	TStrongObjectPtr<UAsyncFunctionResultString> AsyncResult =
		TStrongObjectPtr(NewObject<UAsyncFunctionResultString>());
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
