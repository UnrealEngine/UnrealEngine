// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#if WITH_TOOLSET_REGISTRY
#include "ToolsetRegistry/Toolset.h"

/**
 * ECABridge Toolset
 * 
 * Exposes all ECABridge commands (229+) to the ToolsetRegistry so that other 
 * consumers (AIAssistant, Claude Code, MCP plugin, Monologue, etc.) can discover
 * and invoke them through the standard UE toolset interface.
 * 
 * This wraps FECACommandRegistry, translating between IECACommand and FToolset interfaces:
 *   - GetToolsetJsonSchema() builds JSON Schema from IECACommand::GetParameters()
 *   - ExecuteTool() forwards to FECACommandRegistry::ExecuteCommand()
 */
class ECABRIDGE_API FECABridgeToolset : public UE::ToolsetRegistry::FToolset
{
public:
	FECABridgeToolset();
	virtual ~FECABridgeToolset();

	//~ Begin FToolset interface
	virtual TFuture<TValueOrError<FString, FString>> ExecuteTool(
		const FString& ToolName, const FString& JsonInput) override;

	virtual FString GetToolsetJsonSchema() const override;
	virtual FString GetToolsetName() const override;
	virtual FString GetToolsetVersion() const override;
	//~ End FToolset interface
};
#endif // WITH_TOOLSET_REGISTRY
