// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "UObject/NameTypes.h"

class IPlugin;

/*
 * Toolsets listed without loading the plugins that provide them. A boot that loads a toolset plugin records what it
 * registers (name, version, description and schema) in a per-project catalog. Later boots register a stand-in for
 * each recorded toolset instead of loading its plugin, and the stand-in loads the plugin the first time one of its
 * tools is called. A plugin whose files change since it was recorded loads at boot again and is recorded again.
 *
 * MCP mode only. Game thread only.
 */
namespace UE::Fuel::ToolsetCatalog
{
	/** Reads the catalog. Call once, before any toolset plugin loads. */
	void Initialize();

	/**
	 * Loads the modules of ToolsetPlugin and registers its toolset classes, or registers stand-ins for its toolsets
	 * when the catalog covers it.
	 *
	 * @return The number of modules loaded.
	 */
	int32 LoadToolsetPlugin(const IPlugin& ToolsetPlugin);

	/** Whether the start-up script of a plugin that registers toolsets waits until one of its toolsets is used. */
	bool ShouldDeferToolsetStartupScript(const IPlugin& ToolsetPlugin);

	/** The start-up script of a plugin that registers toolsets is about to run. What it registers is recorded. */
	void OnStartupScriptStarting(const IPlugin& ToolsetPlugin);

	/** A plugin's start-up script has finished running. */
	void OnStartupScriptFinished(FStringView PluginName);
}
