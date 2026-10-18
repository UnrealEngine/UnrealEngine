// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// A module that is never compiled by us, and is only used to group include paths and libraries into a dependency unit.
	/// </summary>
	class UEBuildModuleExternal : UEBuildModule
	{
		public UEBuildModuleExternal(ModuleRules rules, DirectoryReference intermediateDirectory, DirectoryReference intermediateDirectoryNoArch, ILogger logger)
			: base(rules, intermediateDirectory, intermediateDirectoryNoArch, logger)
		{
		}
	}
}
