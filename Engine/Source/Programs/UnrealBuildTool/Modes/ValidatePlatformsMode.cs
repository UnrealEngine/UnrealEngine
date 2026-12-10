// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Validates the various platforms to determine if they are ready for building
	/// </summary>
	internal sealed class ValidatePlatformsMode : IToolMode<ValidatePlatformsMode>
	{
		public static string Name => "ValidatePlatforms";
		public static ToolModeOptions Options => ToolModeOptions.XmlConfig | ToolModeOptions.BuildPlatformsForValidation | ToolModeOptions.SingleInstance;

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by command-line parsing.
		/// <summary>
		/// Platforms to validate
		/// </summary>
		[CommandLine("-Platforms=", ListSeparator = '+')]
		HashSet<UnrealTargetPlatform> _platforms = [];

		/// <summary>
		/// Whether to validate all platforms
		/// </summary>
		[CommandLine("-AllPlatforms")]
		bool _allPlatforms = false;

		/// <summary>
		/// Whether to output SDK versions.
		/// </summary>
		[CommandLine("-OutputSDKs")]
		bool _outputSDKs = false;
#pragma warning restore IDE0044

		/// <summary>
		/// Executes the tool with the given arguments
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			// Output a message if there are any arguments that are still unused
			arguments.ApplyTo(this);
			arguments.CheckAllArgumentsUsed();

			// If the -AllPlatforms argument is specified, add all the known platforms into the list
			if (_allPlatforms)
			{
				_platforms.UnionWith(UnrealTargetPlatform.GetValidPlatforms());
			}

			// Output a line for each registered platform
			List<string> exceptionMessages = [];
			foreach (UnrealTargetPlatform platform in _platforms)
			{
				UEBuildPlatform.TryGetBuildPlatform(platform, out UEBuildPlatform? buildPlatform);
				string platformSDKString = "";
				if (_outputSDKs)
				{
					platformSDKString = "<UNKNOWN>";
					if (buildPlatform != null)
					{
						try
						{
							platformSDKString = UEBuildPlatform.GetSDK(platform)!.GetMainVersion();
						}
						catch (Exception ex)
						{
							exceptionMessages.Add(ex.Message.TrimEnd());
						}
					}
				}

				if (buildPlatform != null && buildPlatform.HasRequiredSDKsInstalled() == SDKStatus.Valid)
				{
					logger.LogInformation("##PlatformValidate: {Platform} VALID {PlatformSdkString}", platform.ToString(), platformSDKString);
				}
				else
				{
					logger.LogInformation("##PlatformValidate: {Platform} INVALID {PlatformSdkString}", platform.ToString(), platformSDKString);
				}
			}
			foreach (string message in exceptionMessages)
			{
				logger.LogInformation("{Message}", message);
			}
			return Task.FromResult(0);
		}
	}
}
