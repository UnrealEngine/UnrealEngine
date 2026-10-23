// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Register all platforms (and in the process, configure all autosdks)
	/// </summary>
	internal sealed class SetupPlatforms : IToolMode<SetupPlatforms>
	{
		public static string Name => "SetupPlatforms";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatforms | ToolModeOptions.SingleInstance;

		/// <summary>
		/// Execute the tool mode
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			return Task.FromResult(0);
		}
	}
}
