// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "ModelContextProtocol.h"

#include "ModelContextProtocolSettings.generated.h"

namespace UE::ModelContextProtocol
{
	MODELCONTEXTPROTOCOL_API FString GetServerUrlPath();
	MODELCONTEXTPROTOCOL_API uint32 GetServerPortNumber();
	MODELCONTEXTPROTOCOL_API bool ShouldAutoStartServer();
}

UCLASS(MinimalAPI, config=EditorPerProjectUserSettings, meta=(DisplayName="Model Context Protocol"))
class UModelContextProtocolSettings : public UDeveloperSettings
{
	GENERATED_BODY()
public:
	UModelContextProtocolSettings();

	/** The URL base path to serve from e.g: "/mcp" -> http://localhost/mcp */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	FString ServerUrlPath = UE::ModelContextProtocol::DefaultServerUrlPath;

	/** If InOutPath fails FHttpPath::IsValidPath, replaces it with UE::ModelContextProtocol::DefaultServerUrlPath and logs a warning. Exposed so the editor-side guard and direct tests can share the same logic. */
	static MODELCONTEXTPROTOCOL_API void EnforceValidServerUrlPath(FString& InOutPath);

#if WITH_EDITOR
	//~ Begin UObject Interface
	MODELCONTEXTPROTOCOL_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject Interface
#endif

	/** The port number to serve from e.g: 8000 -> http://localhost:8000/mcp */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	uint32 ServerPortNumber = UE::ModelContextProtocol::DefaultServerPort;

	/** If true, the HTTP server route will be automatically registered and HTTP listeners started during module startup. */
	UPROPERTY(Config, EditAnywhere, Category="Server")
	bool bAutoStartServer = false;

	/** If true, tools/list returns only list_toolsets, describe_toolset, and call_tool. The LLM discovers toolset tools on demand and dispatches them through call_tool without ever registering them as native MCP tools. If false, every toolset tool is registered natively at startup. */
	UPROPERTY(Config, EditAnywhere, Category="Tools")
	bool bEnableToolSearch = UE::ModelContextProtocol::DefaultToolSearchEnabled;

	/** If true, every image and audio block transmitted through the plugin is written to the ModelContextProtocol subdirectory of the project Saved directory as it is base64-encoded into the protocol payload. Clients that consume media as inline content, such as routing images to vision input, do not otherwise persist it, so this is the only way to retrieve the transmitted media from disk. */
	UPROPERTY(Config, EditAnywhere, Category="Media")
	bool bDumpMediaToDisk = false;
};

