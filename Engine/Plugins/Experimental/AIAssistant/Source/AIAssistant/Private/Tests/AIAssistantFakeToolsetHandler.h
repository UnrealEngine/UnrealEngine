// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AIAssistantToolsetRegistry.h"

#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

#include "AIAssistantTestFlags.h"
#include "AIAssistantToolsetHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{

class FFakeToolset : public IToolsetHandler
{
public:
	static const inline FString SUCCESSFUL_RESULT = FString(TEXT(R"({"result": "success"})"));

	FFakeToolset(const FString& Name);

	TFuture<TValueOrError<FString, FString>> ExecuteTool(
		const FString& ToolName, const FString& JsonInput) override;

	FString GetToolsetJsonSchema() const override;

	FString GetToolsetName() const override;

	FString GetToolsetVersion() const override;

	FString Name;

	TMap<FString, TPromise<TValueOrError<FString, FString>>> ToolPromises;
};

}

#endif
