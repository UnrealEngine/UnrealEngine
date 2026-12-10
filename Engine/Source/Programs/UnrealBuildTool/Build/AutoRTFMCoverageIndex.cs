// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Decides whether a target is built with AutoRTFM closed-function coverage, and generates the coverage index of each
/// of its images when it is.
/// </summary>
/// <remarks>
/// The indexes are packed into an archive that is published with the target's symbols. Generating them needs rtfmcov,
/// which is not distributed to licensees, so that half of this class is in Restricted/NotForLicensees.
/// See Engine/Source/Runtime/AutoRTFM/Documentation/Coverage.md.
/// </remarks>
public static partial class AutoRTFMCoverageIndex
{
	/// <summary>
	/// Returns the target identity recorded in the coverage index and, through AutoRTFM.Build.cs, in the coverage files.
	/// </summary>
	/// <param name="target">The target</param>
	/// <returns>The target name, platform, architectures and configuration, joined by hyphens</returns>
	public static string GetTargetId(ReadOnlyTargetRules target)
		=> $"{target.Name}-{target.Platform}-{target.Architectures}-{target.Configuration}";

	/// <summary>
	/// Returns whether the target is built with closed-function coverage.
	/// </summary>
	/// <remarks>
	/// <see cref="TargetRules.bAutoRTFMCoverage"/> asks for coverage, which takes effect only with the AutoRTFM compiler.
	/// </remarks>
	/// <param name="target">The target</param>
	/// <returns>True if the target records coverage, otherwise false</returns>
	public static bool IsEnabled(ReadOnlyTargetRules target) => target.bAutoRTFMCoverage && target.bUseAutoRTFMCompiler;

	/// <summary>
	/// Adds the actions that index each executable and shared library of a target and pack the indexes into an archive.
	/// </summary>
	/// <remarks>
	/// The archive is written beside the main executable, or beside the first shared library when there is no executable.
	/// </remarks>
	/// <param name="target">The target</param>
	/// <param name="toolChain">The toolchain that links the target, which locates the debug files and the LLVM tools</param>
	/// <param name="makefileBuilder">The builder that the actions are added to</param>
	/// <param name="binaries">The binaries of the target</param>
	/// <param name="intermediateDirectory">The target's intermediate directory, under which the indexes are written</param>
	/// <param name="createDebugInfo">Whether the target is linked with debug information</param>
	/// <returns>The archive, which the caller adds as a symbol file build product, or null if the target links no image</returns>
	internal static FileReference? AddActions(
		ReadOnlyTargetRules target,
		UEToolChain toolChain,
		TargetMakefileBuilder makefileBuilder,
		IEnumerable<UEBuildBinary> binaries,
		DirectoryReference intermediateDirectory,
		bool createDebugInfo)
	{
		FileReference? archive = null;
		bool implemented = false;
		AddRestrictedActions(target, toolChain, makefileBuilder, binaries, intermediateDirectory, createDebugInfo, ref archive, ref implemented);
		if (!implemented)
		{
			throw new BuildLogEventException(
				"{0} is built with bAutoRTFMCoverage, but this engine does not include the AutoRTFM coverage tools. Turn off bAutoRTFMCoverage in {0}.Target.cs.",
				target.Name);
		}

		return archive;
	}

	/// <summary>
	/// Adds the actions that generate and pack the coverage indexes.
	/// </summary>
	/// <remarks>
	/// The implementation is in the Restricted/NotForLicensees half of this class. Where that half is absent, the compiler
	/// removes the call and <paramref name="implemented"/> stays false.
	/// </remarks>
	/// <param name="target">The target</param>
	/// <param name="toolChain">The toolchain that links the target</param>
	/// <param name="makefileBuilder">The builder that the actions are added to</param>
	/// <param name="binaries">The binaries of the target</param>
	/// <param name="intermediateDirectory">The target's intermediate directory</param>
	/// <param name="createDebugInfo">Whether the target is linked with debug information</param>
	/// <param name="archive">Receives the archive, or null if the target links no image</param>
	/// <param name="implemented">Set to true by the implementation</param>
	static partial void AddRestrictedActions(
		ReadOnlyTargetRules target,
		UEToolChain toolChain,
		TargetMakefileBuilder makefileBuilder,
		IEnumerable<UEBuildBinary> binaries,
		DirectoryReference intermediateDirectory,
		bool createDebugInfo,
		ref FileReference? archive,
		ref bool implemented);
}
