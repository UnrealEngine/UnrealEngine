// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "Async/Future.h"
#include "Editor.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistry/BlueprintLibraryToolset.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

bool UToolsetRegistry::IsAvailable()
{
	return UToolsetRegistrySubsystem::Get(TEXT("IsAvailable")).HasValue();
}

void UToolsetRegistry::RegisterToolsetClass(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOG(LogToolsetRegistry, Error, TEXT("Cannot register null toolset class"));
		return;
	}

	if (auto ToolsetRegistrySubsystem =
			UToolsetRegistrySubsystem::Get(TEXT("IsToolsetClassRegistered"));
		ToolsetRegistrySubsystem.HasValue())
	{
		using UE::ToolsetRegistry::FBlueprintLibraryToolset;
		TSharedPtr<FBlueprintLibraryToolset> Toolset =
			MakeShared<FBlueprintLibraryToolset>(InToolsetClass);

		FString ToolsetName = FBlueprintLibraryToolset::GetToolsetClassName(InToolsetClass);
		if (!Toolset->HasValidTools())
		{
			UE_LOG(LogToolsetRegistry, Warning,
				   TEXT("Unable to register Toolset %s: invalid tool list"), *ToolsetName);
			return;
		}

		if (ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.RegisterToolset(Toolset))
		{
			UE_LOG(LogToolsetRegistry, Display,
				TEXT("Registering Toolset %s"), *ToolsetName);
		}
		else
		{
			UE_LOG(LogToolsetRegistry, Warning,
				TEXT("Unable to register Toolset %s"), *ToolsetName);
		}
	}
	else
	{
		UE_LOG(LogToolsetRegistry, Error, TEXT("AIToolsetRegistrySubsystem unavailable"));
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
		UE_LOG(LogToolsetRegistry, Warning, TEXT("Attempting to unregister null toolset class"));
		return;
	}

	if (auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get();
		ToolsetRegistrySubsystem.HasValue())
	{
		FString ToolsetName =
			UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(InToolsetClass);
		TSharedPtr<UE::ToolsetRegistry::FToolset> Handler =
			ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
		if (Handler)
		{
			UE_LOG(LogToolsetRegistry, Display, TEXT("Unregistering Toolset %s"), *ToolsetName);
			ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.UnregisterToolset(Handler);
		}
	}
}

bool UToolsetRegistry::IsToolsetClassRegistered(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		return false;
	}

	if (auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get(TEXT("IsToolsetClassRegistered"));
		ToolsetRegistrySubsystem.HasValue())
	{
		FString ToolsetName =
			UE::ToolsetRegistry::FBlueprintLibraryToolset::GetToolsetClassName(InToolsetClass);
		return ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName) != nullptr;
	}
	return false;
}

bool UToolsetRegistry::IsToolsetRegistered(const FString& InToolsetName)
{
	if (auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get(TEXT("IsToolsetClassRegistered"));
		ToolsetRegistrySubsystem.HasValue())
	{
		return ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.Find(InToolsetName) != nullptr;
	}
	return false;
}

void UToolsetRegistry::ExecuteTool(
	const FString& ToolsetName, const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError)
{
	OutResult.Empty();
	OutError.Empty();

	auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get(TEXT("ExecuteTool"));
	if (ToolsetRegistrySubsystem.HasError())
	{
		OutError = ToolsetRegistrySubsystem.StealError();
		return;
	}

	if (ToolsetRegistrySubsystem.HasValue())
	{
		UE::ToolsetRegistry::FToolDescriptor ToolDescriptor;
		ToolDescriptor.ToolsetName = ToolsetName;
		ToolDescriptor.ToolName = ToolName;
		TFuture<TValueOrError<FString, FString>> Future =
			ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.ExecuteTool(ToolDescriptor, JsonInput);
		// TODO: Block for now, will do proper async handling soon.
		TValueOrError<FString, FString> Result = Future.Get();
		if (Result.HasError())
		{
			OutError = Result.StealError();
		}
		else if (Result.HasValue())
		{
			OutResult = Result.StealValue();
		}
	}
}

FString UToolsetRegistry::GetToolsetJsonSchema(TSubclassOf<UToolsetDefinition> InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOG(LogToolsetRegistry, Warning, TEXT("Attempting to get schema of null toolset class"));
		return FString();
	}

	TSharedPtr<UE::ToolsetRegistry::FBlueprintLibraryToolset> Toolset =
		MakeShared<UE::ToolsetRegistry::FBlueprintLibraryToolset>(InToolsetClass);
	return Toolset ? Toolset->GetToolsetJsonSchema() : FString();
}

FString UToolsetRegistry::GetAllToolsetJsonSchemas()
{
	auto ToolsetRegistrySubsystem = UToolsetRegistrySubsystem::Get(TEXT("GetAllToolsetJsonSchemas"));
	FString SchemaString;
	if (ToolsetRegistrySubsystem.HasValue())
	{
		SchemaString = ToolsetRegistrySubsystem.GetValue()->ToolsetRegistry.GetToolsetJsonSchemas();
	}
	return SchemaString;
}

