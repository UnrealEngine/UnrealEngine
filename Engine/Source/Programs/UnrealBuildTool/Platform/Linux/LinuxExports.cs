// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			CreateSymbolStripper(logger)(sourceFile, targetFile);
		}

		/// <summary>
		/// Registers the Linux SDK if needed and creates the toolchain once, returning a delegate that strips a single file with it. The delegate
		/// can be invoked concurrently for different files; creating it is not thread safe, so do that on a single thread.
		/// </summary>
		/// <param name="logger">Logger for output</param>
		/// <returns>A delegate taking the source and target file</returns>
		public static System.Action<FileReference, FileReference> CreateSymbolStripper(ILogger logger)
		{
			LinuxPlatformSDK? linuxSDK = UEBuildPlatformSDK.GetSDKForPlatform("Linux") as LinuxPlatformSDK;

			if (linuxSDK == null)
			{
				linuxSDK = new LinuxPlatformSDK(logger);
				UEBuildPlatformSDK.RegisterSDKForPlatform(linuxSDK, "Linux", true);
			}

			LinuxToolChain toolChain = new(LinuxPlatform.DefaultHostArchitecture, linuxSDK, ClangToolChainOptions.None, logger);
			toolChain.ValidateStripTool();
			return (sourceFile, targetFile) => toolChain.StripSymbols(sourceFile, targetFile, logger);
		}
	}
}
