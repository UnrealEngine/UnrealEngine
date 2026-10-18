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
		/// <param name="SourceFile"></param>
		/// <param name="TargetFile"></param>
		/// <param name="Logger">Logger for output</param>
		public static void StripSymbols(FileReference SourceFile, FileReference TargetFile, ILogger Logger)
		{
			LinuxPlatformSDK? linuxSDK = UEBuildPlatformSDK.GetSDKForPlatform("Linux") as LinuxPlatformSDK;

			if (linuxSDK == null)
			{
				linuxSDK = new LinuxPlatformSDK(Logger);
				UEBuildPlatformSDK.RegisterSDKForPlatform(linuxSDK, "Linux", true);
			}

			LinuxToolChain toolChain = new(LinuxPlatform.DefaultHostArchitecture, linuxSDK, ClangToolChainOptions.None, Logger);
			toolChain.StripSymbols(SourceFile, TargetFile, Logger);
		}
	}
}
