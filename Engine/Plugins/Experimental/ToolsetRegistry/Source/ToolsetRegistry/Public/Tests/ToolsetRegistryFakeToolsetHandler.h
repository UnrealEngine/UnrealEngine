// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Async/Future.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "UObject/StrongObjectPtr.h"

#include "ToolsetRegistryToolsetHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::ToolsetRegistry
{

class TOOLSETREGISTRY_API FFakeToolset : public IToolsetHandler
{
public:
	static const inline FString SUCCESSFUL_RESULT = FString(TEXT(R"({"result": "success"})"));

	FFakeToolset(const FString& Name);
	virtual ~FFakeToolset();

	TFuture<TValueOrError<FString, FString>> ExecuteTool(
		const FString& ToolName, const FString& JsonInput) override;

	FString GetToolsetJsonSchema() const override;

	FString GetToolsetName() const override;

	FString GetToolsetVersion() const override;

	TSharedPtr<TPromise<TValueOrError<FString, FString>>> AddFakeToolCall(
		const FString& ToolName,
		TPromise<TValueOrError<FString, FString>>&& Promise =
			TPromise<TValueOrError<FString, FString>>());

private:
	FString Name;
	TMap<FString, TSharedPtr<TPromise<TValueOrError<FString, FString>>>> ToolPromises;
};

}

#endif
