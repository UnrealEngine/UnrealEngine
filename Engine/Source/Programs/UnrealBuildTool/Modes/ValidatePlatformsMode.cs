// Copyright Epic Games, Inc. All Rights Reserved.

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
		HashSet<UnrealTargetPlatform> Platforms = [];

		/// <summary>
		/// Whether to validate all platforms
		/// </summary>
		[CommandLine("-AllPlatforms")]
		bool bAllPlatforms = false;

		/// <summary>
		/// Whether to output SDK versions.
		/// </summary>
		[CommandLine("-OutputSDKs")]
		bool bOutputSDKs = false;
#pragma warning restore IDE0044

		/// <summary>
		/// Executes the tool with the given arguments
		/// </summary>
		/// <param name="Arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="Logger"></param>
		public Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			// Output a message if there are any arguments that are still unused
			Arguments.ApplyTo(this);
			Arguments.CheckAllArgumentsUsed();

			// If the -AllPlatforms argument is specified, add all the known platforms into the list
			if (bAllPlatforms)
			{
				Platforms.UnionWith(UnrealTargetPlatform.GetValidPlatforms());
			}

			// Output a line for each registered platform
			List<string> exceptionMessages = [];
			foreach (UnrealTargetPlatform platform in Platforms)
			{
				UEBuildPlatform.TryGetBuildPlatform(platform, out UEBuildPlatform? buildPlatform);
				string platformSDKString = "";
				if (bOutputSDKs)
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
					Logger.LogInformation("##PlatformValidate: {Platform} VALID {PlatformSdkString}", platform.ToString(), platformSDKString);
				}
				else
				{
					Logger.LogInformation("##PlatformValidate: {Platform} INVALID {PlatformSdkString}", platform.ToString(), platformSDKString);
				}
			}
			foreach (string message in exceptionMessages)
			{
				Logger.LogInformation("{Message}", message);
			}
			return Task.FromResult(0);
		}
	}
}
