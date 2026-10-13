// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocolClientConfig.generated.h"

/** Supported AI coding clients for MCP configuration file generation. */
UENUM()
enum class EModelContextProtocolClient : uint8
{
	/** Claude Code: `.mcp.json` in project root */
	ClaudeCode,
	/** Cursor: `.cursor/mcp.json` in project root */
	Cursor,
	/** VS Code / Copilot: `.vscode/mcp.json` in project root */
	VSCode,
	/** Gemini CLI: `.gemini/settings.json` in project root */
	Gemini,
	/** Codex CLI: `.codex/config.toml` in project root (TOML, write-once) */
	Codex,
	Count UMETA(Hidden)
};

namespace UE::ModelContextProtocol::ClientConfiguration
{
	/**
	 * Returns the directory client configuration files are written to.
	 *
	 * @param BaseDirectory The root directory for config files. Defaults to FPaths::RootDir() in source builds or FPaths::ProjectDir() in installed builds if empty.
	 */
	MODELCONTEXTPROTOCOLENGINE_API FString GetRootDirectory(const FString& BaseDirectory = FString());

	/** Returns the configuration file path for Client, relative to the configuration root directory, or an empty string if Client is unknown. */
	MODELCONTEXTPROTOCOLENGINE_API FString GetRelativePath(EModelContextProtocolClient Client);

	/**
	 * Returns the configuration file path Write would use for Client, or an empty string if Client is unknown.
	 *
	 * @param Client The target AI client.
	 * @param BaseDirectory The root directory for config files. Defaults to FPaths::RootDir() in source builds or FPaths::ProjectDir() in installed builds if empty.
	 */
	MODELCONTEXTPROTOCOLENGINE_API FString GetFilePath(EModelContextProtocolClient Client, const FString& BaseDirectory = FString());

	/**
	 * Returns the absolute path of the UnrealInsightsMCP trace analyzer in the engine binaries directory, falling back to the NotForLicensees engine binaries directory, or an empty string if it is not present.
	 * TODO: This is for shipping 43.00. Clean this up quickly with a generic solution. DO NOT copy this pattern!
	 */
	MODELCONTEXTPROTOCOLENGINE_API FString GetTraceAnalyzerExePath();

	/**
	 * Generates an MCP client configuration file.
	 *
	 * JSON formats (ClaudeCode, Cursor, VSCode, Gemini) are created or updated, preserving existing entries.
	 * TOML format (Codex) is written once; logs error and returns false if file already exists.
	 *
	 * @param Client The target AI client.
	 * @param Port The MCP server port number.
	 * @param UrlPath The MCP server URL path (e.g., "/mcp").
	 * @param BaseDirectory The root directory for config files. Defaults to FPaths::RootDir() in source builds or FPaths::ProjectDir() in installed builds if empty.
	 * @param TraceAnalyzerExePath The executable registered as the unreal-insights stdio server. Not registered if empty.
	 * @return true if the file was written successfully.
	 * @see EModelContextProtocolClient
	 */
	MODELCONTEXTPROTOCOLENGINE_API bool Write(EModelContextProtocolClient Client, uint32 Port, const FString& UrlPath, const FString& BaseDirectory = FString(), const FString& TraceAnalyzerExePath = GetTraceAnalyzerExePath());

	/**
	 * Generates MCP client configuration files for all supported clients.
	 *
	 * @param Port The MCP server port number.
	 * @param UrlPath The MCP server URL path (e.g., "/mcp").
	 * @param BaseDirectory The root directory for config files. Defaults to FPaths::RootDir() in source builds or FPaths::ProjectDir() in installed builds if empty.
	 * @param TraceAnalyzerExePath The executable registered as the unreal-insights stdio server. Not registered if empty.
	 * @return Number of files successfully written.
	 */
	MODELCONTEXTPROTOCOLENGINE_API int32 WriteAll(uint32 Port, const FString& UrlPath, const FString& BaseDirectory = FString(), const FString& TraceAnalyzerExePath = GetTraceAnalyzerExePath());
}
