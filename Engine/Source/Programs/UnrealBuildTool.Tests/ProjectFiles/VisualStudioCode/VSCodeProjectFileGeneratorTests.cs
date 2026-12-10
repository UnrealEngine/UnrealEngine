// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the scripts and flag arguments that the Visual Studio Code generator takes from the build script resolver for its native tasks
/// </summary>
[TestClass]
public class VSCodeProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that the native build task runs Build.bat on Win64 and the host Build.sh on Mac and Linux, with no flag arguments
	/// </summary>
	[TestMethod]
	public void NativeBuildTaskRunsBuildBatOnWin64AndTheHostBuildShOnMacAndLinuxWithNoFlagArguments()
	{
		(UnrealTargetPlatform HostPlatform, string ExpectedPath)[] hosts = [(UnrealTargetPlatform.Win64, "Build.bat"), (UnrealTargetPlatform.Mac, "Mac/Build.sh"), (UnrealTargetPlatform.Linux, "Linux/Build.sh")];
		foreach ((UnrealTargetPlatform hostPlatform, string expectedPath) in hosts)
		{
			(FileReference script, IReadOnlyList<string> flagArguments) = VSCodeProjectFileGenerator.GetNativeTaskCommand(hostPlatform, false);
			AssertScript(hostPlatform, expectedPath, script);
			AssertFlagArguments(hostPlatform, BuildScriptFlags.None, flagArguments);
		}
	}

	/// <summary>
	/// Checks that the native clean task runs Clean.bat on Win64, with no flag arguments
	/// </summary>
	[TestMethod]
	public void NativeCleanTaskRunsCleanBatWithNoFlagArgumentsOnWin64()
	{
		(FileReference script, IReadOnlyList<string> flagArguments) = VSCodeProjectFileGenerator.GetNativeTaskCommand(UnrealTargetPlatform.Win64, true);
		AssertScript(UnrealTargetPlatform.Win64, "Clean.bat", script);
		AssertFlagArguments(UnrealTargetPlatform.Win64, BuildScriptFlags.None, flagArguments);
	}

	/// <summary>
	/// Checks that the native clean task runs the host Build.sh on Mac and Linux, with the -clean argument
	/// </summary>
	[TestMethod]
	public void NativeCleanTaskRunsTheHostBuildShWithTheCleanArgumentOnMacAndLinux()
	{
		foreach (UnrealTargetPlatform hostPlatform in (UnrealTargetPlatform[])[UnrealTargetPlatform.Mac, UnrealTargetPlatform.Linux])
		{
			(FileReference script, IReadOnlyList<string> flagArguments) = VSCodeProjectFileGenerator.GetNativeTaskCommand(hostPlatform, true);
			AssertScript(hostPlatform, $"{hostPlatform}/Build.sh", script);
			AssertFlagArguments(hostPlatform, BuildScriptFlags.Clean, flagArguments);
		}
	}

	/// <summary>
	/// Checks that the native build and clean tasks throw on an Android host, which has no build script
	/// </summary>
	[TestMethod]
	public void NativeTaskOnAnAndroidHostThrowsArgumentExceptionForBuildAndClean()
	{
		foreach (bool clean in (bool[])[false, true])
		{
			Assert.ThrowsExactly<ArgumentException>(() => VSCodeProjectFileGenerator.GetNativeTaskCommand(UnrealTargetPlatform.Android, clean), $"clean {clean}");
		}
	}

	/// <summary>
	/// Checks that a script is at the expected path under the engine directory, and that it exists when the tests run on that host
	/// </summary>
	/// <param name="hostPlatform">The host platform</param>
	/// <param name="expectedPath">Path of the expected script relative to Engine/Build/BatchFiles, with '/' separators</param>
	/// <param name="script">The script to check</param>
	private static void AssertScript(UnrealTargetPlatform hostPlatform, string expectedPath, FileReference script)
	{
		DirectoryReference batchFilesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles");
		Assert.AreEqual(FileReference.Combine(batchFilesDirectory, expectedPath.Split('/')), script, $"{expectedPath} on {hostPlatform}");
		if (hostPlatform == BuildHostPlatform.Current.Platform)
		{
			Assert.IsTrue(FileReference.Exists(script), script.FullName);
		}
	}

	/// <summary>
	/// Checks that flag arguments are the argument list of the given flags
	/// </summary>
	/// <param name="hostPlatform">The host platform</param>
	/// <param name="flags">The flags whose argument list is expected</param>
	/// <param name="flagArguments">The flag arguments to check</param>
	private static void AssertFlagArguments(UnrealTargetPlatform hostPlatform, BuildScriptFlags flags, IReadOnlyList<string> flagArguments)
	{
		string[] expected = [.. BuildScriptArguments.GetFlagArgumentList(flags)];
		string[] actual = [.. flagArguments];
		CollectionAssert.AreEqual(expected, actual, $"{flags} on {hostPlatform}");
	}
}
