// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "ModelContextProtocolSettings.generated.h"

namespace UE::ModelContextProtocol
{
	MODELCONTEXTPROTOCOLENGINE_API bool ShouldAutoStartServer();
	MODELCONTEXTPROTOCOLENGINE_API uint32 GetServerPortNumber();
	MODELCONTEXTPROTOCOLENGINE_API FString GetServerUrlPath();
}

UCLASS(MinimalAPI, config=EditorPerProjectUserSettings, defaultconfig, meta=(DisplayName="Model Context Protocol"))
class UModelContextProtocolSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:

	/** The URL base path to serve from e.g: "/mcp" -> http://localhost/mcp */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	FString ServerUrlPath = TEXT("/mcp");
	
	/** The port number to serve from e.g: 8000 -> http://localhost:8000/mcp */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	uint32 ServerPortNumber = 8000;

	/**
	 * If true, the HTTP server route will be automatically registered and HTTP listeners started during module startup.
	 */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	bool bAutoStartServer = false;
};

