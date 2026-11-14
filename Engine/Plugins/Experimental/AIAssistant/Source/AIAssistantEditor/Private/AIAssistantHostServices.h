// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AIAssistantWebApplication.h"

namespace UE::AIAssistant
{
	FWebHostServices CreateEditorWebApplicationHostServices();

	// Describe the editor's MCP server as a one-element ACP server array. Return unset when the
	// MCP module is not loaded or its server is not running. This does not start the server.
	TOptional<FString> FindEditorMcpServersRawJson();
}
