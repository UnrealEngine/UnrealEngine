// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the scripts that the build script resolver finds for each host platform, and for the target arguments and flags that follow a build script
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
	/// Checks that the target arguments are the target, platform and configuration on Win64, Mac and Linux in every configuration but Unknown
	/// </summary>
	[TestMethod]
	public void TargetArgumentsAreTargetPlatformAndConfigurationOnWin64MacAndLinuxInDebugDebugGameDevelopmentTestAndShipping()
	{
		UnrealTargetConfiguration[] configurations = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown)];
		UnrealTargetConfiguration[] namedConfigurations = [UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.DebugGame, UnrealTargetConfiguration.Development, UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping];
		CollectionAssert.AreEqual(namedConfigurations, configurations);
		string[] configurationNames = ["Debug", "DebugGame", "Development", "Test", "Shipping"];

		(UnrealTargetPlatform Platform, string Name)[] platforms = [(UnrealTargetPlatform.Win64, "Win64"), (UnrealTargetPlatform.Mac, "Mac"), (UnrealTargetPlatform.Linux, "Linux")];
		foreach ((UnrealTargetPlatform platform, string platformName) in platforms)
		{
			for (int index = 0; index < configurations.Length; index++)
			{
				Assert.AreEqual($"UnrealGame {platformName} {configurationNames[index]}", BuildScriptArguments.GetTargetArguments("UnrealGame", platform, configurations[index]));
			}
		}
	}

	/// <summary>
	/// Checks that the BuildShaderCompileWorker flag is -buildscw, which the Build.sh scripts of the Mac and Linux hosts compare each argument with
	/// </summary>
	[TestMethod]
	public void BuildShaderCompileWorkerFlagIsTheBuildscwArgumentThatMacAndLinuxBuildShTest()
	{
		string argument = BuildScriptArguments.GetFlagArguments(BuildScriptFlags.BuildShaderCompileWorker);
		Assert.AreEqual("-buildscw", argument);
		foreach (string hostName in (string[])["Mac", "Linux"])
		{
			FileReference script = FileReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles", hostName, "Build.sh");
			StringAssert.Contains(FileReference.ReadAllText(script), $"[[ $i == \"{argument}\" ]]", StringComparison.Ordinal);
		}
	}

	/// <summary>
	/// Checks that the Clean flag is the option of GlobalOptions.Mode whose value is Clean
	/// </summary>
	[TestMethod]
	public void CleanFlagIsTheCleanOptionOfGlobalOptionsMode()
	{
		CommandLineAttribute option = GetCommandLineAttributes(typeof(GlobalOptions).GetProperty(nameof(GlobalOptions.Mode))).Single(attribute => attribute.Value == "Clean");
		Assert.AreEqual(option.Prefix, BuildScriptArguments.GetFlagArguments(BuildScriptFlags.Clean), true);
	}

	/// <summary>
	/// Checks that the Deploy flag is the option of TargetRules.bDeployAfterCompile
	/// </summary>
	[TestMethod]
	public void DeployFlagIsTheDeployOptionOfTargetRulesDeployAfterCompile()
	{
		CommandLineAttribute option = GetCommandLineAttributes(typeof(TargetRules).GetProperty(nameof(TargetRules.bDeployAfterCompile))).Single();
		Assert.AreEqual(option.Prefix, BuildScriptArguments.GetFlagArguments(BuildScriptFlags.Deploy), true);
	}

	/// <summary>
	/// Checks that the argument list of each combination of the flags holds the arguments of the set flags in the order -buildscw, -clean, -deploy
	/// </summary>
	[TestMethod]
	public void FlagArgumentListOfEachCombinationOfBuildShaderCompileWorkerCleanAndDeployIsBuildscwCleanDeployInThatOrder()
	{
		BuildScriptFlags[] singleFlags = [.. Enum.GetValues<BuildScriptFlags>().Where(flag => flag != BuildScriptFlags.None)];
		BuildScriptFlags[] namedFlags = [BuildScriptFlags.BuildShaderCompileWorker, BuildScriptFlags.Clean, BuildScriptFlags.Deploy];
		CollectionAssert.AreEqual(namedFlags, singleFlags);
		string[] flagArguments = ["-buildscw", "-clean", "-deploy"];

		for (int combination = 1; combination < 1 << singleFlags.Length; combination++)
		{
			BuildScriptFlags flags = BuildScriptFlags.None;
			List<string> expected = [];
			for (int index = 0; index < singleFlags.Length; index++)
			{
				if ((combination & (1 << index)) != 0)
				{
					flags |= singleFlags[index];
					expected.Add(flagArguments[index]);
				}
			}
			string[] actual = [.. BuildScriptArguments.GetFlagArgumentList(flags)];
			CollectionAssert.AreEqual(expected, actual, flags.ToString());
		}

		string[] allFlagArguments = [.. BuildScriptArguments.GetFlagArgumentList(BuildScriptFlags.BuildShaderCompileWorker | BuildScriptFlags.Clean | BuildScriptFlags.Deploy)];
		string[] expectedAllFlagArguments = ["-buildscw", "-clean", "-deploy"];
		CollectionAssert.AreEqual(expectedAllFlagArguments, allFlagArguments);
	}

	/// <summary>
	/// Checks that the argument list of no flags is empty
	/// </summary>
	[TestMethod]
	public void FlagArgumentListOfNoneIsEmpty()
	{
		Assert.IsEmpty(BuildScriptArguments.GetFlagArgumentList(BuildScriptFlags.None));
	}

	/// <summary>
	/// Checks that the arguments of all three flags are -buildscw -clean -deploy
	/// </summary>
	[TestMethod]
	public void FlagArgumentsOfBuildShaderCompileWorkerCleanAndDeployAreBuildscwCleanDeploy()
	{
		Assert.AreEqual("-buildscw -clean -deploy", BuildScriptArguments.GetFlagArguments(BuildScriptFlags.BuildShaderCompileWorker | BuildScriptFlags.Clean | BuildScriptFlags.Deploy));
	}

	/// <summary>
	/// Checks that the arguments of no flags are an empty string
	/// </summary>
	[TestMethod]
	public void FlagArgumentsOfNoneAreEmpty()
	{
		Assert.AreEqual("", BuildScriptArguments.GetFlagArguments(BuildScriptFlags.None));
	}

	/// <summary>
	/// Checks the Build.sh flags on the Mac and Linux hosts for every target type on the host, IOS and TVOS, with and without cleaning: BuildShaderCompileWorker only for an editor, Clean only when cleaning, and Deploy only without cleaning on the Mac host for IOS and TVOS
	/// </summary>
	[TestMethod]
	public void BuildShFlagsOnMacAndLinuxHostsForEveryTargetTypeOnHostIOSAndTVOSWithAndWithoutClean()
	{
		foreach (UnrealTargetPlatform hostPlatform in (UnrealTargetPlatform[])[UnrealTargetPlatform.Mac, UnrealTargetPlatform.Linux])
		{
			foreach (TargetType targetType in Enum.GetValues<TargetType>())
			{
				foreach (UnrealTargetPlatform platform in (UnrealTargetPlatform[])[hostPlatform, UnrealTargetPlatform.IOS, UnrealTargetPlatform.TVOS])
				{
					foreach (bool clean in (bool[])[true, false])
					{
						BuildScriptFlags flags = BuildScriptArguments.GetBuildShFlags(hostPlatform, targetType, platform, clean);
						string context = $"{targetType} {platform} on {hostPlatform}, clean {clean}";
						Assert.AreEqual(targetType == TargetType.Editor, flags.HasFlag(BuildScriptFlags.BuildShaderCompileWorker), context);
						Assert.AreEqual(clean, flags.HasFlag(BuildScriptFlags.Clean), context);
						Assert.AreEqual(!clean && hostPlatform == UnrealTargetPlatform.Mac && (platform == UnrealTargetPlatform.IOS || platform == UnrealTargetPlatform.TVOS), flags.HasFlag(BuildScriptFlags.Deploy), context);
					}
				}
			}
		}
	}

	/// <summary>
	/// Checks that the Build.sh arguments put the quoted project path, unchanged, after the target arguments and before the flags
	/// </summary>
	[TestMethod]
	public void BuildShArgumentsOfUnrealEditorMacDevelopmentWithQuotedProjectPathBuildscwAndCleanPutTheUnchangedPathBeforeFlags()
	{
		Assert.AreEqual("UnrealEditor Mac Development -Project=\"/Users/Dev/My Game/Game.uproject\" -buildscw -clean", BuildScriptArguments.GetBuildShArguments("UnrealEditor", UnrealTargetPlatform.Mac, UnrealTargetConfiguration.Development, "\"/Users/Dev/My Game/Game.uproject\"", BuildScriptFlags.BuildShaderCompileWorker | BuildScriptFlags.Clean));
	}

	/// <summary>
	/// Checks that the Build.sh arguments without a project or flags are the target arguments only
	/// </summary>
	[TestMethod]
	public void BuildShArgumentsOfUnrealGameLinuxShippingWithoutProjectOrFlagsAreTheTargetArgumentsOnly()
	{
		Assert.AreEqual("UnrealGame Linux Shipping", BuildScriptArguments.GetBuildShArguments("UnrealGame", UnrealTargetPlatform.Linux, UnrealTargetConfiguration.Shipping, null, BuildScriptFlags.None));
	}

	/// <summary>
	/// Gets the command-line attributes of a member
	/// </summary>
	/// <param name="member">The member, which must exist</param>
	/// <returns>The attributes</returns>
	private static IEnumerable<CommandLineAttribute> GetCommandLineAttributes(MemberInfo? member)
	{
		Assert.IsNotNull(member);
		return member.GetCustomAttributes<CommandLineAttribute>();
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
