// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Async/Future.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/Toolset.h"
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

bool UToolsetRegistry::IsAvailable()
{
	return FToolsetRegistry::Get() != nullptr;
}

void UToolsetRegistry::RegisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
#if WITH_EDITOR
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

	FToolsetManifestEntry Entry = BakeEntryForToolsetClass(InToolsetClass);
	const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(InToolsetClass);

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
#else
	ensureMsgf(false, TEXT("RegisterToolsetClass at runtime is not yet implemented; the runtime path needs to look up the pre-baked entry from a loaded UToolsetRegistryManifest instead of baking from UFunction metadata."));
#endif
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
#if WITH_EDITOR
	if (!InToolsetClass)
	{
		UE_LOGF(LogToolsetRegistry, Warning, "Attempting to get schema of null toolset class");
		return FString();
	}

	const FToolsetManifestEntry Entry = BakeEntryForToolsetClass(InToolsetClass);
	return Entry.JsonSchema;
#else
	ensureMsgf(false, TEXT("GetToolsetJsonSchema at runtime is not yet implemented; the runtime path needs to look up the schema from a loaded UToolsetRegistryManifest instead of baking from UFunction metadata."));
	return FString();
#endif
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
