// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the scripts and flag arguments that the Visual Studio Code generator takes from the build script resolver for its native tasks, for the compile commands of its modules, and for the projects of its engine-root C++ properties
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
	/// Checks that the MSVC compile command of a module has the toolchain definition ALPHA=1 and the toolchain undefinition BETA, in that order, between its forced include and its module definition GAMMA=1, and not the toolchain machine option -mavx
	/// </summary>
	[TestMethod]
	public void ModuleCompileCommandWithSlashDHasToolchainDefinitionAlphaThenUndefinitionBetaBetweenForcedIncludeAndModuleDefinitionGammaAndNoMachineOptionMavx()
	{
		AssertModuleCompileCommand(false, "/FI", "/D", "/U", false);
	}

	/// <summary>
	/// Checks that the clang compile command of a module has the toolchain machine option -mavx, the toolchain definition ALPHA=1 and the toolchain undefinition BETA, in that order, between its forced include and its module definition GAMMA=1
	/// </summary>
	[TestMethod]
	public void ModuleCompileCommandWithMinusDHasMachineOptionMavxThenToolchainDefinitionAlphaThenUndefinitionBetaBetweenForcedIncludeAndModuleDefinitionGamma()
	{
		AssertModuleCompileCommand(true, "-include", "-D", "-U", true);
	}

	/// <summary>
	/// Checks that the engine-root C++ properties of the game project ZetaGame, written for a project outside the engine folder, take the engine project and ZetaGame, in file name order, and not the other project BetaProject
	/// </summary>
	[TestMethod]
	public void EngineRootProjectsOfZetaGameAreTheEngineProjectThenZetaGameWithoutBetaProject()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		TestVSCodeProjectFileGenerator generator = new();
		ProjectFile zetaGame = generator.AddProjectFile(rootDirectory, "ZetaGame");
		ProjectFile engine = generator.AddProjectFile(rootDirectory, generator.EngineProjectFileNameBase);
		generator.AddProjectFile(rootDirectory, "BetaProject");

		List<ProjectFile> projects = generator.GetEngineRootProjects([zetaGame]);

		ProjectFile[] expected = [engine, zetaGame];
		CollectionAssert.AreEqual(expected, projects);
	}

	/// <summary>
	/// Checks the compile command of a module with one forced include under a test directory, the module definition GAMMA=1, the toolchain machine option -mavx, the toolchain definition ALPHA=1 and the toolchain undefinition BETA
	/// </summary>
	/// <param name="usingClang">Whether the command takes the clang form</param>
	/// <param name="forceIncludeSwitch">The expected switch of a forced include</param>
	/// <param name="definitionSwitch">The expected switch of a definition</param>
	/// <param name="undefinitionSwitch">The expected switch of an undefinition</param>
	/// <param name="hasMachineOption">Whether the command is expected to hold the machine option</param>
	private static void AssertModuleCompileCommand(bool usingClang, string forceIncludeSwitch, string definitionSwitch, string undefinitionSwitch, bool hasMachineOption)
	{
		const string ModuleDefinition = "GAMMA=1";
		ToolchainDefines toolchainDefines = new(["ALPHA=1"], ["BETA"]) { MachineOptions = ["-mavx"] };
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference forceIncludeFile = FileReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Definitions.h");
		CppCompileEnvironment compileEnvironment = TestStubTargets.CreateGlobalCompileEnvironment();
		compileEnvironment.ForceIncludeFiles.Add(FileItem.GetItemByFileReference(forceIncludeFile));
		compileEnvironment.Definitions.Add(ModuleDefinition);

		string command = VSCodeProjectFileGenerator.GetModuleCompileCommand(compileEnvironment, toolchainDefines, usingClang);

		string[] expectedLines =
		[
			$"{forceIncludeSwitch} \"{forceIncludeFile.FullName}\" ",
			.. hasMachineOption ? [$"{toolchainDefines.MachineOptions[0]} "] : Array.Empty<string>(),
			$"{definitionSwitch} \"{toolchainDefines.Definitions[0]}\" ",
			$"{undefinitionSwitch} \"{toolchainDefines.Undefinitions[0]}\" ",
			$"{definitionSwitch} \"{ModuleDefinition}\" ",
		];
		Assert.AreEqual(String.Concat(expectedLines.Select(x => x + Environment.NewLine)), command);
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

	/// <summary>
	/// A Visual Studio Code generator whose project files the test adds
	/// </summary>
	private sealed class TestVSCodeProjectFileGenerator()
		: VSCodeProjectFileGenerator(null, new CSharpProjectCache(NullLogger.Instance))
	{
		/// <summary>
		/// Adds a generated project file
		/// </summary>
		/// <param name="rootDirectory">The directory of the project file</param>
		/// <param name="projectName">The name of the project file</param>
		/// <returns>The project file</returns>
		public ProjectFile AddProjectFile(DirectoryReference rootDirectory, string projectName)
		{
			ProjectFile projectFile = AllocateProjectFile(FileReference.Combine(rootDirectory, projectName + ProjectFileExtension), rootDirectory);
			GeneratedProjectFiles.Add(projectFile);
			AllProjectFilesModified = true;
			return projectFile;
		}
	}
}
