// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::ToolsetRegistry::Private
{
	/** Publishes the Markdown skills of mounted plugins while AgentMarkdownSkills.Enabled is on. Game thread. */
	void StartMarkdownSkillProvider();

	/** Withdraws the published Markdown skills and ends scanning. Game thread. */
	void StopMarkdownSkillProvider();
}
