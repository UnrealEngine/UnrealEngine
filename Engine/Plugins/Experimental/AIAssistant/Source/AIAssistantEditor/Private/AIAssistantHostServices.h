// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AIAssistantWebApplication.h"

namespace UE::AIAssistant
{
	FWebHostServices CreateEditorWebApplicationHostServices();

	// Whether the agent undo queue tracks a conversation's pending files when the
	// EnableAgentUndoQueue dev option is absent or unusable.
	inline constexpr bool DefaultEnableAgentUndoQueue = true;

	// Names the settings module registered a section under, and whether the host shows it.
	struct FSettingsSectionPath
	{
		FName Container;
		FName Category;
		FName Section;
		// False when the host's permission list hides the section, as UEFN does for Editor
		// Preferences sections it has not allow-listed. The viewer selects nothing for one.
		bool bVisible = false;
	};

	// Resolve the section a page names to the names the settings module registered it under. The
	// category and section match by registered name first, then by the name the settings window
	// shows, without regard to case. Return unset when the settings module has no such section.
	TOptional<FSettingsSectionPath> FindSettingsSection(const FOpenSettingsRequest& Request);

	// Save a code snippet from the page to a new file under Saved/AIAssistant/Snippets, for the code editor to open.
	// The language picks the extension from a fixed list; a language whose files could run, or an unknown one, gets
	// .txt. Return the file's absolute path, or empty when the snippet is too large or the file cannot be written.
	FString WriteCodeEditorSnippet(const FString& Content, const FString& Language);

	// Describe the editor's MCP server as a one-element ACP server array. Return unset when the
	// MCP module is not loaded or its server is not running. This does not start the server.
	TOptional<FString> FindEditorMcpServersRawJson();
}
