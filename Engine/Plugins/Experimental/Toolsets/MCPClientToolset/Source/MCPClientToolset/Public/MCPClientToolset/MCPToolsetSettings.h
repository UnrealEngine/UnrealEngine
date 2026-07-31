// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "MCPToolsetSettings.generated.h"

/** Transport protocol for an MCP server connection. */
UENUM(BlueprintType)
enum class EMCPTransport : uint8
{
	SSE            UMETA(DisplayName="Legacy SSE (HTTP+SSE)"),
	StreamableHTTP UMETA(DisplayName="Streamable HTTP"),
	Stdio          UMETA(DisplayName="Local stdio (launch a process)")
};

/** Authentication method for an MCP server connection. */
UENUM(BlueprintType)
enum class EMCPAuth : uint8
{
	None        UMETA(DisplayName="None"),
	BearerToken UMETA(DisplayName="Bearer Token (API Key)"),
	OAuth2      UMETA(DisplayName="OAuth 2.0 (Authorization Code + PKCE)")
};

/** Configuration for a single MCP server connection. */
USTRUCT(BlueprintType)
struct FMCPServerConfig
{
	GENERATED_BODY()

	// ---- Common (apply to every transport) ----

	/** Display name for this MCP server (used as the toolset name). */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server")
	FString Name;

	/** What this server's tools do, e.g. "Reads and writes Jira issues". Surfaced to
	 *  the AI as context. Falls back to a generic line if empty. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server")
	FString Description;

	/** When non-zero, the subsystem retries the connection at this interval (seconds) */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server", meta = (ClampMin = "0", UIMin = "0"))
	float RetryIntervalSeconds = 0.0f;

	/** Transport protocol to use when connecting to this server. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server")
	EMCPTransport Transport = EMCPTransport::SSE;

	// ---- Transport-conditional (shown based on Transport above) ----

	/** Base URL of the MCP server (e.g., http://localhost:3000). */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport != EMCPTransport::Stdio", EditConditionHides))
	FString ServerUrl;

	/** Optional API key sent as "Authorization: Bearer <ApiKey>". */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport != EMCPTransport::Stdio", EditConditionHides))
	FString ApiKey;

	/** Authentication method to use when connecting to this server. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport != EMCPTransport::Stdio", EditConditionHides))
	EMCPAuth Auth = EMCPAuth::BearerToken;

	/** OAuth 2.0 client ID. Leave empty to use RFC 7591 dynamic client registration
	 *  (the server assigns a client ID automatically - no app registration required). */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport != EMCPTransport::Stdio && Auth == EMCPAuth::OAuth2", EditConditionHides))
	FString OAuthClientId;

	/** OAuth 2.0 scope string, e.g. "read:me offline_access" (required when Auth = OAuth2). */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport != EMCPTransport::Stdio && Auth == EMCPAuth::OAuth2", EditConditionHides))
	FString OAuthScope;

	/** Local port for the OAuth callback listener. 0 = auto-scan 49152-49162;
	 *  non-zero = bind only that port (use when the OAuth app allowlists a fixed port). */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server", meta = (ClampMin = "0", ClampMax = "65535",
		EditCondition = "Transport != EMCPTransport::Stdio && Auth == EMCPAuth::OAuth2", EditConditionHides))
	int32 OAuthCallbackPort = 0;

	/** Absolute path to the executable to launch as a local MCP server. The process must speak
	 *  MCP JSON-RPC 2.0 as newline-delimited JSON over stdin/stdout. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport == EMCPTransport::Stdio", EditConditionHides))
	FString ExePath;

	/** Command-line arguments passed to the executable. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server",
		meta = (EditCondition = "Transport == EMCPTransport::Stdio", EditConditionHides))
	TArray<FString> Args;

	// ---- Bottom ----

	/** Whether this server config is active. Disabled configs are skipped on startup. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Server")
	bool bEnabled = true;

	/** True when the config has the endpoint its transport needs: stdio launches ExePath; HTTP/SSE connect to ServerUrl. */
	bool HasEndpoint() const
	{
		return Transport == EMCPTransport::Stdio ? !ExePath.IsEmpty() : !ServerUrl.IsEmpty();
	}
};

/** Editor settings for MCP (Model Context Protocol) server connections.
 *  Configure servers under Editor Preferences > Plugins > MCP Toolset Servers. */
UCLASS(Config = EditorPerProjectUserSettings, meta = (DisplayName = "MCP Toolset Servers"), MinimalAPI)
class UMCPToolsetSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UMCPToolsetSettings();

	/** List of MCP servers to connect to on editor startup. */
	UPROPERTY(EditAnywhere, Config, Category = "MCP Servers")
	TArray<FMCPServerConfig> MCPServers;

	virtual FName GetContainerName() const override { return FName("Editor"); }
	virtual FName GetCategoryName() const override { return FName("Plugins"); }
	virtual FName GetSectionName() const override { return FName("MCP Toolset Servers"); }

#if WITH_EDITOR
	/** Triggers a live refresh of MCP server connections when the MCPServers array changes, from
	 *  the Editor Preferences UI or a programmatic config edit, so enables/disables/URL changes
	 *  take effect without a restart. */
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
