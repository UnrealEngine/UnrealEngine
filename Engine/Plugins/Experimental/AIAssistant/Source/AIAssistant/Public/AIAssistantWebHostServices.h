// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Async/Future.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/ValueOrError.h"

#include "ToolsetRegistry/ToolCallContext.h"

#include "AIAssistantAssetTypes.h"
#include "AIAssistantStagingBackend.h"
#include "AIAssistantToolAccessPreference.h"

class FDragDropEvent;

namespace UE::ToolsetRegistry
{
	class FToolsetRegistry;
}

namespace UE::AIAssistant
{
	class FAgentProcessHost;
	class IHostSignIn;

	struct FWebHostServices
	{
		TFunction<EAIAssistantToolAccessPreference()> GetDefaultToolAccessPreference = []() { return EAIAssistantToolAccessPreference::None; };
		TFunction<TSharedPtr<IAgentStagingBackend>(const FString&)> CreateStagingBackend;
		TFunction<void()> PrepareSuccessfulToolCompletion;
		TFunction<TOptional<TArray<FAssistantAssetRef>>(const FDragDropEvent&)> GetDroppedAssets;
		TFunction<void(const FString&)> RevealAsset;
		// Optional factory for the page's agent process host. An unset factory disables the binding.
		TFunction<TUniquePtr<FAgentProcessHost>()> CreateAgentProcessHost;
		// Describes the host's MCP server for agents, or returns unset when there is none.
		TFunction<TOptional<FString>()> FindEditorMcpServers;
		// Shows a Content Browser folder, such as /Game/Foo. An unset function disables folder links.
		TFunction<void(const FString&)> RevealFolder;
		// Shows a file or folder on disk in the platform file browser. An unset function disables file links.
		TFunction<void(const FString&)> RevealFile;
		TFunction<TOptional<FAssistantAssetInfo>(const FString&)> GetAssetInfo;
		TFunction<TFuture<TValueOrError<FString, FString>>(const FString&, const FString&, UE::ToolsetRegistry::FToolCallContext)> ExecuteTool;
		TSharedPtr<UE::ToolsetRegistry::FToolsetRegistry> ToolsetRegistry;
		// Agent environment name to report to the backend. When empty, the name follows the
		// UEFN mode: UEFN or UE.
		FString AgentEnvironmentName;
		// The host's own sign-in. When unset, the frontend always runs its own sign-in.
		TSharedPtr<IHostSignIn> HostSignIn;
	};
}
