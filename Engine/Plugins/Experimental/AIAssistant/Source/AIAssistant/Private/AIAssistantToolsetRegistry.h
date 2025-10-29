// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantToolsetHandler.h"

namespace UE::AIAssistant {

	// Descriptor for a tool within a toolset.
	struct FToolDescriptor
	{
		FString ToolsetName;
		FString ToolName;

		static TValueOrError<FToolDescriptor, FString> FromString(
			const FString& ToolsetAndToolName, bool LogErrors = false);
	};

	// Registry for AI Assistant toolsets. Allows registering, unregistering, finding, and executing
	// tools from toolsets.
	class FToolsetRegistry {
	public:
		// Register a toolset handler. Returns true if registration was successful.
		bool RegisterToolset(TSharedPtr<IToolsetHandler> ToolsetHandler);

		// Unregister a toolset handler. Returns true if unregistration was successful.
		bool UnregisterToolset(TSharedPtr<IToolsetHandler> ToolsetHandler);

		// Find a registered toolset handler by name, and optionally log errors.
		TSharedPtr<IToolsetHandler>* Find(
			const FString& ToolsetName, bool LogErrors = false, FString* ErrorMessasge = nullptr);

		// Execute a tool from a registered toolset handler.
		// 
		// If there is an error in attempting to execute a tool, such as a tool not existing,
		// the future will contain an error string.
		TFuture<TValueOrError<FJsonObject, FString>> ExecuteTool(
			const FString& ToolName, const FJsonObject& JsonInput);

		// Execute a tool from a registered toolset handler.
		// 
		// If there is an error in attempting to execute a tool, such as a tool not existing,
		// the future will contain an error string.
		TFuture<TValueOrError<FJsonObject, FString>> ExecuteTool(
			const FToolDescriptor& ToolDescriptor, const FJsonObject& JsonInput);

	private:
		// The set of registered toolset handlers.
		TMap<FString, TSharedPtr<IToolsetHandler>> ToolsetHandlers;
	};

}
