// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Templates/ValueOrError.h"

namespace UE::AIAssistant
{
	// Universal interface that all toolsets must implement.
	class IToolsetHandler
	{
	public:
		virtual ~IToolsetHandler() = default;

		// Executes a tool with the given name and JSON input, returning a future with the JSON
		// output.
		virtual TFuture<TValueOrError<FJsonObject, FString>> ExecuteTool(
			const FString& ToolName, const FJsonObject& JsonInput) = 0;

		// Returns the JSON schema for the toolset
		virtual FJsonObject GetToolsetJsonSchema() const = 0;

		// Returns the name of the toolset
		virtual FString GetToolsetName() const = 0;

		// Returns the version of the toolset
		virtual FString GetToolsetVersion() const = 0;
	};

}
