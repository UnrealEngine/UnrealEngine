// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantBPToolsetRegistry.h"

#include "Async/Future.h"
#include "Editor.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantLog.h"

#include "AIAssistantSubsystem.h"
#include "AIAssistantToolset.h"
#include "AIAssistantToolsetHandler.h"
#include "AIAssistantToolsetRegistry.h"

void UAIAssistantToolsetRegistry::RegisterToolsetClass(UClass* InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOG(LogAIAssistant, Error, TEXT("Cannot register null toolset class"));
		return;
	}

	if (auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("IsToolsetClassRegistered"));
		AssistantSubsystem.HasValue())
	{
		FString ToolsetName = InToolsetClass->GetName();
		TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Wrapper =
			MakeShared<UE::AIAssistant::FToolsetLibraryWrapper>(InToolsetClass);

		if (!Wrapper->HasValidTools())
		{
			UE_LOG(LogAIAssistant, Warning,
				   TEXT("Unable to register Toolset %s: invalid tool list"), *ToolsetName);
			return;
		}

		if (AssistantSubsystem.GetValue()->ToolsetRegistry.RegisterToolset(Wrapper))
		{
			UE_LOG(LogAIAssistant, Display, TEXT("Registering Toolset %s"), *ToolsetName);
		}
		else
		{
			UE_LOG(LogAIAssistant, Warning, TEXT("Unable to register Toolset %s"), *ToolsetName);
		}
	}
	else
	{
		UE_LOG(LogAIAssistant, Error, TEXT("AIAssistantSubsystem unavailable"));
	}
}

void UAIAssistantToolsetRegistry::UnregisterToolsetClass(UClass* InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOG(LogAIAssistant, Warning, TEXT("Attempting to unregister null toolset class"));
		return;
	}

	if (auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("IsToolsetClassRegistered"));
		AssistantSubsystem.HasValue())
	{
		FString ToolsetName = InToolsetClass->GetName();
		TSharedPtr<UE::AIAssistant::IToolsetHandler>* PtrToHandler = AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
		if (PtrToHandler)
		{
			TSharedPtr<UE::AIAssistant::IToolsetHandler> Handler = *PtrToHandler;
			UE_LOG(LogAIAssistant, Display, TEXT("Unregistering Toolset %s"), *ToolsetName);
			AssistantSubsystem.GetValue()->ToolsetRegistry.UnregisterToolset(*PtrToHandler);
		}
	}
	else
	{
		UE_LOG(LogAIAssistant, Error, TEXT("AIAssistantSubsystem unavailable"));
	}
}

bool UAIAssistantToolsetRegistry::IsToolsetClassRegistered(UClass* InToolsetClass)
{
	if (!InToolsetClass)
	{
		return false;
	}

	if (auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("IsToolsetClassRegistered"));
		AssistantSubsystem.HasValue())
	{
		FString ToolsetName = InToolsetClass->GetName();
		return AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName) != nullptr;
	}
	return false;
}

bool UAIAssistantToolsetRegistry::IsToolsetRegistered(const FString& InToolsetName)
{
	if (auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("IsToolsetClassRegistered"));
		AssistantSubsystem.HasValue())
	{
		return AssistantSubsystem.GetValue()->ToolsetRegistry.Find(InToolsetName) != nullptr;
	}
	return false;
}

void UAIAssistantToolsetRegistry::ExecuteTool(
	const FString& ToolsetName, const FString& ToolName, const FString& JsonInput, FString& OutResult, FString& OutError)
{
	OutResult.Empty();
	OutError.Empty();

	auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("ExecuteTool"));
	if (AssistantSubsystem.HasError())
	{
		OutError = AssistantSubsystem.StealError();
		return;
	}

	if (AssistantSubsystem.HasValue())
	{
		UE::AIAssistant::FToolDescriptor ToolDescriptor;
		ToolDescriptor.ToolsetName = ToolsetName;
		ToolDescriptor.ToolName = ToolName;
		TFuture<TValueOrError<FString, FString>> Future =
			AssistantSubsystem.GetValue()->ToolsetRegistry.ExecuteTool(ToolDescriptor, JsonInput);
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

FString UAIAssistantToolsetRegistry::GetToolsetJsonSchema(UClass* InToolsetClass)
{
	if (!InToolsetClass)
	{
		UE_LOG(LogAIAssistant, Warning, TEXT("Attempting to get schema of null toolset class"));
		return FString();
	}

	TSharedPtr<UE::AIAssistant::FToolsetLibraryWrapper> Wrapper =
		MakeShared<UE::AIAssistant::FToolsetLibraryWrapper>(InToolsetClass);
	return Wrapper ? Wrapper->GetToolsetJsonSchema() : FString();
}
