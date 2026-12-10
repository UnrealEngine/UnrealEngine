// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public Mac functions exposed to UAT
	/// </summary>
	public static class MacExports
	{
		/// <summary>
		/// Describes the architecture of the host. Note - this ignores translation.
		/// IsRunningUnderRosetta can be used to detect that we're running under translation
		/// </summary>
		public static UnrealArch HostArchitecture => IsRunningOnAppleArchitecture ? UnrealArch.Arm64 : UnrealArch.X64;

		/// <summary>
		/// Cached result for AppleArch check
		/// </summary>
		private static bool? s_isRunningOnAppleArchitectureVar;

		/// <summary>
		/// Cached result for Rosetta check
		/// </summary>
		private static bool? s_isRunningUnderRosettaVar;

		/// <summary>
		/// Returns true if we're running under Rosetta 
		/// </summary>
		/// <returns></returns>
		public static bool IsRunningUnderRosetta
		{
			get
			{
				if (!s_isRunningUnderRosettaVar.HasValue)
				{
					string translatedOutput = Utils.RunLocalProcessAndReturnStdOut("/usr/sbin/sysctl", "sysctl", null);
					s_isRunningUnderRosettaVar = translatedOutput.Contains("sysctl.proc_translated: 1", StringComparison.Ordinal);
				}

				return s_isRunningUnderRosettaVar.Value;
			}
		}

		/// <summary>
		/// Returns true if we're running on Apple architecture (either natively which dotnet will do, or under Rosetta)
		/// </summary>
		/// <returns></returns>
		public static bool IsRunningOnAppleArchitecture
		{
			get
			{
				if (!s_isRunningOnAppleArchitectureVar.HasValue)
				{
					// On an m1 mac this appears to be where the brand is.
					string brandOutput = Utils.RunLocalProcessAndReturnStdOut("/usr/sbin/sysctl", "-n machdep.cpu.brand_string", null);
					s_isRunningOnAppleArchitectureVar = brandOutput.Contains("Apple", StringComparison.Ordinal) || IsRunningUnderRosetta;
				}

				return s_isRunningOnAppleArchitectureVar.Value;
			}
		}

		/// <summary>
		/// Strips symbols from a file
		/// </summary>
		/// <param name="sourceFile">The input file</param>
		/// <param name="targetFile">The output file</param>
		/// <param name="logger"></param>
		public static void StripSymbols(FileReference sourceFile, FileReference targetFile, ILogger logger)
		{
			CreateSymbolStripper(logger)(sourceFile, targetFile);
		}

		/// <summary>
		/// Creates the toolchain once, returning a delegate that strips a single file with it. The delegate can be invoked concurrently for
		/// different files; creating it is not thread safe, so do that on a single thread.
		/// </summary>
		/// <param name="logger">Logger for output</param>
		/// <returns>A delegate taking the source and target file</returns>
		public static System.Action<FileReference, FileReference> CreateSymbolStripper(ILogger logger)
		{
			MacToolChain toolChain = new(null, ClangToolChainOptions.None, logger);
			if (!File.Exists(Path.Combine(AppleToolChainSettings.ToolchainDir.FullName, "strip")))
			{
				throw new BuildException("Unable to find the strip tool in {0}", AppleToolChainSettings.ToolchainDir.FullName);
			}
			return (sourceFile, targetFile) => toolChain.StripSymbols(sourceFile, targetFile);
		}
	}
}
