// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantFakeToolsetHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	FFakeToolset::FFakeToolset(const FString& Name) :
		Name(Name)
	{
		ToolPromises.Add(
			TEXT("SomeTool"),
			MakeFulfilledPromise<TValueOrError<FString, FString>>(MakeValue(SUCCESSFUL_RESULT)));
	}

	TFuture<TValueOrError<FString, FString>> FFakeToolset::ExecuteTool(
		const FString& ToolName, const FString& JsonInput)
	{
		if (!ToolPromises.Contains(ToolName))
		{
			return MakeFulfilledPromise<TValueOrError<FString, FString>>(
				MakeError(FString(TEXT("Tool not found")))).GetFuture();
		}

		return ToolPromises[ToolName].GetFuture();
	}

	FString FFakeToolset::GetToolsetJsonSchema() const
	{
		// This does not generate actual JSON schema. This is just a simplified form
		// for testing.
		FString Tools;
		bool bFirst = true;
		for (const auto& [ToolName, ToolPromise] : ToolPromises)
		{
			if (!bFirst) Tools += ",";
			bFirst = false;
			Tools += FString::Printf(TEXT(R"json("%s.%s")json"), *GetToolsetName(), *ToolName);
		}
		FString ToolsetSchema = FString::Printf(TEXT(
			R"json({"name":"%s","tools":[%s]})json"), *GetToolsetName(), *Tools);
		return ToolsetSchema;
	}

	FString FFakeToolset::GetToolsetName() const
	{
		return Name;
	}

	FString FFakeToolset::GetToolsetVersion() const
	{
		return TEXT("1.0");
	}
}

#endif