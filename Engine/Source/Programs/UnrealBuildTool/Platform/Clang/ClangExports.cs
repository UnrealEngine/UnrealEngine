// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public Clang functions exposed to UAT
	/// </summary>
	public static class ClangExports
	{
		/// <summary>
		/// Merges raw or indexed PGO profiles into one indexed profile, with the given llvm-profdata
		/// </summary>
		/// <param name="profdataPath">The toolchain's llvm-profdata, which must match the instrumented binaries' compiler</param>
		/// <param name="inputFiles">Profiles to merge</param>
		/// <param name="outputProfile">Indexed profile to write</param>
		/// <param name="logger">Logger for output</param>
		public static void MergeProfiles(string profdataPath, IEnumerable<string> inputFiles, string outputProfile, ILogger logger)
		{
			if (File.Exists(outputProfile))
			{
				new FileInfo(outputProfile).IsReadOnly = false;
			}

			string inputs = string.Concat(inputFiles.Select(inputFile => $" \"{inputFile}\""));
			int returnCode = Utils.RunLocalProcessAndLogOutput(new ProcessStartInfo(profdataPath, $"merge{inputs} -o \"{outputProfile}\""), logger);
			if (returnCode != 0)
			{
				throw new BuildException("{0} failed to merge profile data. Error code {1}.", Path.GetFileName(profdataPath), returnCode);
			}

			if (!File.Exists(outputProfile))
			{
				throw new BuildException("Profile data merging completed, but the profdata output file (\"{0}\") was not found.", outputProfile);
			}
		}

		/// <summary>
		/// The LLVM version of the given llvm-profdata, or null if it can't be determined
		/// </summary>
		/// <param name="profdataPath">The toolchain's llvm-profdata</param>
		public static VersionNumber? GetProfdataVersion(string profdataPath)
		{
			// Vendor builds print their own version first, e.g. "Vendor version 1.2.3 LLVM version 21.1.8"
			string versionText = Utils.RunLocalProcessAndReturnStdOut(profdataPath, "--version");
			Match versionMatch = Regex.Match(versionText, @"LLVM version (\d+(?:\.\d+)*)");
			return versionMatch.Success && VersionNumber.TryParse(versionMatch.Groups[1].Value, out VersionNumber? version) ? version : null;
		}
	}
}
