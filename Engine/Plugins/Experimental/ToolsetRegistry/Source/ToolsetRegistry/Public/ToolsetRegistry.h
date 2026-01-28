// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Variant.h"
#include "Templates/SharedPointer.h"

#include "ToolsetRegistryToolsetHandler.h"

namespace UE::ToolsetRegistry
{

	// Descriptor for a tool within a toolset.
	struct TOOLSETREGISTRY_API FToolDescriptor
	{
		FString ToolsetName;
		FString ToolName;

		static TValueOrError<FToolDescriptor, FString> FromString(
			const FString& ToolsetAndToolName, bool LogErrors = false);
	};

	// Registry for AI toolsets. Allows registering, unregistering, finding, and executing
	// tools from toolsets.
	class TOOLSETREGISTRY_API FToolsetRegistry {
	public:
		FToolsetRegistry();
		~FToolsetRegistry();

		// Register a toolset handler. Returns true if registration was successful.
		bool RegisterToolset(TSharedPtr<IToolsetHandler> ToolsetHandler);

		// Unregister a toolset handler. Returns true if unregistration was successful.
		bool UnregisterToolset(TSharedPtr<IToolsetHandler> ToolsetHandler);

		// Find a registered toolset handler by name, and optionally log errors.
		TSharedPtr<IToolsetHandler> Find(
			const FString& ToolsetName, bool LogErrors = false, FString* ErrorMessasge = nullptr);

		// Execute a tool from a registered toolset handler.
		// 
		// If there is an error in attempting to execute a tool, such as a tool not existing,
		// the future will contain an error string.
		TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FString& ToolName, const FString& JsonInput);

		// Execute a tool from a registered toolset handler.
		// 
		// If there is an error in attempting to execute a tool, such as a tool not existing,
		// the future will contain an error string.
		TFuture<TValueOrError<FString, FString>> ExecuteTool(
			const FToolDescriptor& ToolDescriptor, const FString& JsonInput);

		// Get the JSON schemas for all registered toolsets.
		// Returns a JSON list concatenating all registered Toolset schemas.
		FString GetToolsetJsonSchemas() const;
		
		// Delegate to be called when the toolset registry changes.
		DECLARE_MULTICAST_DELEGATE(FOnToolsetRegistryChanged);

		// Get the delegate for toolset registry changes.
		FOnToolsetRegistryChanged& OnToolsetRegistered()
		{
			return OnToolsetRegistryChanged;
		}

	private:
		// The set of registered toolset handlers.
		TMap<FString, TSharedPtr<IToolsetHandler>> ToolsetHandlers;

		// Callbacks to be called when the toolset registry changes.
		FOnToolsetRegistryChanged OnToolsetRegistryChanged;
	};

}
