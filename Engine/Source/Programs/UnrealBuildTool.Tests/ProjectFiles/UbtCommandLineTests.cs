// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the scripts that the build script resolver finds for each host platform
/// </summary>
[TestClass]
public class UbtCommandLineTests
{
	/// <summary>
	/// Checks that a Win64 host resolves Build.bat, Rebuild.bat, Clean.bat, RunUBT.bat and RunUAT.bat, and that each exists when the tests run on a Win64 host
	/// </summary>
	[TestMethod]
	public void Win64HostResolvesBuildBatRebuildBatCleanBatRunUBTBatAndRunUATBat()
	{
		AssertScripts(UnrealTargetPlatform.Win64, new()
		{
			[BuildScriptKind.Build] = "Build.bat",
			[BuildScriptKind.Rebuild] = "Rebuild.bat",
			[BuildScriptKind.Clean] = "Clean.bat",
			[BuildScriptKind.RunUBT] = "RunUBT.bat",
			[BuildScriptKind.RunUAT] = "RunUAT.bat",
		});
	}

	/// <summary>
	/// Checks that a Mac host resolves Mac/Build.sh, RunUBT.sh and RunUAT.sh, and that each exists when the tests run on a Mac host
	/// </summary>
	[TestMethod]
	public void MacHostResolvesMacBuildShRunUBTShAndRunUATSh()
	{
		AssertScripts(UnrealTargetPlatform.Mac, new()
		{
			[BuildScriptKind.Build] = "Mac/Build.sh",
			[BuildScriptKind.RunUBT] = "RunUBT.sh",
			[BuildScriptKind.RunUAT] = "RunUAT.sh",
		});
	}

	/// <summary>
	/// Checks that a Linux host resolves Linux/Build.sh, RunUBT.sh and RunUAT.sh, and that each exists when the tests run on a Linux host
	/// </summary>
	[TestMethod]
	public void LinuxHostResolvesLinuxBuildShRunUBTShAndRunUATSh()
	{
		AssertScripts(UnrealTargetPlatform.Linux, new()
		{
			[BuildScriptKind.Build] = "Linux/Build.sh",
			[BuildScriptKind.RunUBT] = "RunUBT.sh",
			[BuildScriptKind.RunUAT] = "RunUAT.sh",
		});
	}

	/// <summary>
	/// Checks that Mac and Linux hosts have no Rebuild or Clean script, and that getting one throws
	/// </summary>
	[TestMethod]
	public void MacAndLinuxHostsHaveNoRebuildOrCleanScript()
	{
		foreach (UnrealTargetPlatform hostPlatform in (UnrealTargetPlatform[])[UnrealTargetPlatform.Mac, UnrealTargetPlatform.Linux])
		{
			foreach (BuildScriptKind kind in (BuildScriptKind[])[BuildScriptKind.Rebuild, BuildScriptKind.Clean])
			{
				Assert.IsFalse(BuildScriptResolver.TryGetScript(kind, hostPlatform, out FileReference? script), $"{kind} on {hostPlatform}");
				Assert.IsNull(script);
				Assert.ThrowsExactly<ArgumentException>(() => BuildScriptResolver.GetScript(kind, hostPlatform));
			}
		}
	}

	/// <summary>
	/// Checks that a host resolves exactly the expected scripts under the engine directory, and that each exists when the tests run on that host
	/// </summary>
	/// <param name="hostPlatform">The host platform</param>
	/// <param name="expectedScripts">Path of each expected script relative to Engine/Build/BatchFiles, with '/' separators</param>
	private static void AssertScripts(UnrealTargetPlatform hostPlatform, Dictionary<BuildScriptKind, string> expectedScripts)
	{
		DirectoryReference batchFilesDirectory = DirectoryReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles");
		foreach (BuildScriptKind kind in Enum.GetValues<BuildScriptKind>())
		{
			bool resolved = BuildScriptResolver.TryGetScript(kind, hostPlatform, out FileReference? script);
			Assert.AreEqual(expectedScripts.TryGetValue(kind, out string? expectedPath), resolved, $"{kind} on {hostPlatform}");
			if (script != null && expectedPath != null)
			{
				Assert.AreEqual(FileReference.Combine(batchFilesDirectory, expectedPath.Split('/')), script);
				Assert.AreEqual(script, BuildScriptResolver.GetScript(kind, hostPlatform));
				Assert.IsTrue(script.IsUnderDirectory(Unreal.EngineDirectory), script.FullName);
				if (hostPlatform == BuildHostPlatform.Current.Platform)
				{
					Assert.IsTrue(FileReference.Exists(script), script.FullName);
				}
			}
		}
	}
}
