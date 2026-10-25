// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public Linux functions exposed to UAT
	/// </summary>
	public static class LinuxExports
	{
		/// <summary>
		/// 
		/// </summary>
		/// <param name="sourceFile"></param>
		/// <param name="targetFile"></param>
		/// <param name="logger">Logger for output</param>
		public static void StripSymbols(FileReference sourceFile, FileReference targetFile, ILogger logger)
		{
			LinuxPlatformSDK? linuxSDK = UEBuildPlatformSDK.GetSDKForPlatform("Linux") as LinuxPlatformSDK;

			if (linuxSDK == null)
			{
				linuxSDK = new LinuxPlatformSDK(logger);
				UEBuildPlatformSDK.RegisterSDKForPlatform(linuxSDK, "Linux", true);
			}

			LinuxToolChain toolChain = new(LinuxPlatform.DefaultHostArchitecture, linuxSDK, ClangToolChainOptions.None, logger);
			toolChain.StripSymbols(sourceFile, targetFile, logger);
		}
	}
}
