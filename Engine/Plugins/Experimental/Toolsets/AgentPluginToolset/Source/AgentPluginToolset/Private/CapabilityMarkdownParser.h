// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/UnrealString.h"

namespace UE::AgentPluginToolset::Private
{
	/**
	 * A parsed capability Markdown file: its name and description frontmatter fields and the Markdown body that follows them.
	 * Indented continuation lines are folded into the top-level field value. Nested YAML is not modelled.
	 */
	struct FCapabilityMarkdownFile
	{
		/// Only name and description are returned; other frontmatter fields are ignored.
		TMap<FString, FString> Fields;

		/// Everything after the closing frontmatter delimiter, with leading blank lines removed.
		FString Body;
	};

	/**
	 * Parses a capability Markdown file that starts with a '---' delimited YAML frontmatter block.
	 * Plain, single-quoted, double-quoted, literal ('|') and folded ('>') scalars are supported. YAML indentation indicators are not supported.
	 * Double-quoted scalars support '\\n', '\\t', '\\"', '\\\\', and '\\/' escapes.
	 * @param FileContents The whole file as text.
	 * @param OutFile Receives the parsed fields and body when parsing succeeds.
	 * @param bIncludeBody Whether OutFile includes the Markdown body.
	 * @return False when the frontmatter block or a supported scalar is malformed.
	 */
	AGENTPLUGINTOOLSET_API bool TryParseCapabilityMarkdown(const FString& FileContents, FCapabilityMarkdownFile& OutFile, bool bIncludeBody = true);
}
