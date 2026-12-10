// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores information about where a module rules object came from, and how it can be used. 
	/// </summary>
	internal class ModuleRulesContext
	{
		/// <summary>
		/// The scope for this module. Used to validate references to other modules.
		/// </summary>
		public RulesScope Scope { get; set; }

		/// <summary>
		/// The default directory for output files
		/// </summary>
		public DirectoryReference DefaultOutputBaseDir { get; set; }

		/// <summary>
		/// The plugin that this module belongs to
		/// </summary>
		public PluginInfo? Plugin { get; set; }

		/// <summary>
		/// Whether this module should be included in the default hot reload set
		/// </summary>
		public bool CanHotReload { get; set; }

		/// <summary>
		/// Whether this module should be compiled with optimization disabled in DebugGame configurations (ie. whether it's a game module).
		/// </summary>
		public bool CanBuildDebugGame { get; set; }

		/// <summary>
		/// Whether this module can be used for generating shared PCHs
		/// </summary>
		public bool CanUseForSharedPCH { get; set; }

		/// <summary>
		/// Whether to treat this module as a game module for UHT ordering
		/// </summary>
		public bool ClassifyAsGameModuleForUHT { get; set; }

		/// <summary>
		/// The default module type for UnrealHeaderTool. Do not use this for inferring other things about the module.
		/// </summary>
		public UHTModuleType? DefaultUHTModuleType { get; set; }

		/// <summary>
		/// Constructor
		/// </summary>
		public ModuleRulesContext(RulesScope scope, DirectoryReference defaultOutputBaseDir)
		{
			Scope = scope;
			DefaultOutputBaseDir = defaultOutputBaseDir;
			CanUseForSharedPCH = true;
		}

		/// <summary>
		/// Copy constructor
		/// </summary>
		/// <param name="other">The context to copy from</param>
		public ModuleRulesContext(ModuleRulesContext other)
		{
			Scope = other.Scope;
			DefaultOutputBaseDir = other.DefaultOutputBaseDir;
			Plugin = other.Plugin;
			CanHotReload = other.CanHotReload;
			CanBuildDebugGame = other.CanBuildDebugGame;
			CanUseForSharedPCH = other.CanUseForSharedPCH;
			ClassifyAsGameModuleForUHT = other.ClassifyAsGameModuleForUHT;
			DefaultUHTModuleType = other.DefaultUHTModuleType;
		}
	}
}
