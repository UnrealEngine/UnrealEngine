// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Future.h"
#include "Containers/UnrealString.h"
#include "Templates/ValueOrError.h"

#define UE_API TOOLSETREGISTRY_API

namespace UE::ToolsetRegistry
{
	/// Base class for toolsets.
	class FToolset
	{
	public:
		UE_API FToolset();
		UE_API virtual ~FToolset();

		/// Executes a tool with the given name and JSON input.
		/// 
		/// @param ToolName Name of the tool to execute.
		/// @param JsonInput JSON argument(s) for the tool.
		///
		/// @returns A future with the JSON output or an error string if it failed.
		virtual TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FString& ToolName, const FString& JsonInput) = 0;

		/// Get the JSON schema for all tools supported by ExecuteTool().
		virtual FString GetToolsetJsonSchema() const = 0;

		/// Returns the name of the toolset
		virtual FString GetToolsetName() const = 0;

		/// Returns the version of the toolset
		virtual FString GetToolsetVersion() const = 0;

		/// Returns a description of what this toolset does and when it should be used.
		virtual FString GetToolsetDescription() const = 0;

		/// Returns the UClass that implements this toolset, if any.
		virtual UClass* GetToolsetClass() const { return nullptr; }
	};

}

#undef UE_API