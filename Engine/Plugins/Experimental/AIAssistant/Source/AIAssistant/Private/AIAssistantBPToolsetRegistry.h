// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Editor.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantLog.h"
#include "AIAssistantSubsystem.h"
#include "AIAssistantToolsetRegistry.h"
#include "AIAssistantToolsetHandler.h"

#include "AIAssistantBPToolsetRegistry.generated.h"

// Blueprint-accessible wrapper to allow queries against the AI Assistant Toolset Registry.
UCLASS()
class AIASSISTANT_API UAIAssistantToolsetRegistry : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintPure, Category="ToolsetRegistry")
	static bool IsToolsetRegistered(const FString& ToolsetName)
	{
		auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("IsToolsetRegistered"));
		return AssistantSubsystem.HasValue() &&
			static_cast<bool>(AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName));
	}

	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void UnregisterToolsetByName(const FString& ToolsetName)
	{
		auto AssistantSubsystem = UAIAssistantSubsystem::Get(TEXT("UnregisterToolsetByName"));
		if (AssistantSubsystem.HasValue())
		{
			TSharedPtr<UE::AIAssistant::IToolsetHandler>* PtrToHandler =
				AssistantSubsystem.GetValue()->ToolsetRegistry.Find(ToolsetName);
			if (PtrToHandler)
			{
				TSharedPtr<UE::AIAssistant::IToolsetHandler> Handler = *PtrToHandler;
				UE_LOG(LogAIAssistant, Display, TEXT("Unregistering Toolset %s"), *ToolsetName);
				AssistantSubsystem.GetValue()->ToolsetRegistry.UnregisterToolset(Handler);
			}
		}
	}

	UFUNCTION(BlueprintCallable, Category="ToolsetRegistry")
	static void ExecuteTool(const FString& ToolsetName, const FString& ToolName, const FString& JsonInput,
							FString& OutResult, FString& OutError)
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
};
