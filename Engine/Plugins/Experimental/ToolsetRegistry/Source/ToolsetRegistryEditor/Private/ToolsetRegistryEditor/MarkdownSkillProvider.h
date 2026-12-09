// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

namespace UE::ToolsetRegistry::Private
{
	/** Publishes the Markdown skills of mounted plugins while AgentMarkdownSkills.Enabled is on. Game thread. */
	void StartMarkdownSkillProvider();

	/** Withdraws the published Markdown skills and ends scanning. Game thread. */
	void StopMarkdownSkillProvider();
}
