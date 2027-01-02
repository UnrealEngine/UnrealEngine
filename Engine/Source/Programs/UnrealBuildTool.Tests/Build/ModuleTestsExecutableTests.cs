// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests the executable of a target that builds a module's tests
/// </summary>
[TestClass]
[DoNotParallelize]
public class ModuleTestsExecutableTests
{
	/// <summary>
	/// The families of a module's test program write the same executable. The link's command line only names its response file, and virtual paths
	/// hide the folders above the configuration folder, so the path below that folder has to name the family. The last folder is the configuration.
	/// </summary>
	[TestMethod]
	public void TestFamiliesLinkFromTheirOwnFolder()
	{
		// Only test mode takes the name of a module for a target
		bool wasInTestMode = TestModuleRules.InTestMode;
		TestModuleRules.InTestMode = true;
		try
		{
			UEBuildBinary plain = CreateExecutable();
			UEBuildBinary engine = CreateExecutable("-CompileAgainstEngine");
			UEBuildBinary editor = CreateExecutable("-CompileAgainstEditor");

			Assert.AreEqual(plain.OutputFilePath, engine.OutputFilePath);
			Assert.AreEqual(plain.OutputFilePath, editor.OutputFilePath);
			AssertEndsWith("Development/ModuleTests/Development", plain.IntermediateDirectory);
			AssertEndsWith("Development/EngineModuleTests/Development", engine.IntermediateDirectory);
			AssertEndsWith("Development/EditorModuleTests/Development", editor.IntermediateDirectory);
		}
		finally
		{
			TestModuleRules.InTestMode = wasInTestMode;
		}
	}

	/// <summary>
	/// Creates the executable of the target that builds the tests of the Curves module
	/// </summary>
	/// <param name="arguments">Command line arguments of the target</param>
	/// <returns>The executable</returns>
	private static UEBuildBinary CreateExecutable(params string[] arguments)
	{
		TestLogger logger = new();
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(null, "Curves", false, false, false, null, false, logger);
		TargetRules rules = rulesAssembly.CreateTargetRules("Curves", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, null, new CommandLineArguments(arguments), logger, isTestTarget: true);
		UEBuildTarget target = new(new TargetDescriptor(null, rules.Name, rules.Platform, rules.Configuration, new UnrealArchitectures(UnrealArch.X64), null), new ReadOnlyTargetRules(rules), rulesAssembly);
		target.SetupBinaries(logger);
		return target.Binaries[0];
	}

	/// <summary>
	/// Checks the last folders of a path
	/// </summary>
	/// <param name="expected">The expected folders, with forward slashes</param>
	/// <param name="directory">The path</param>
	private static void AssertEndsWith(string expected, DirectoryReference directory)
	{
		Assert.EndsWith($"/{expected}", directory.FullName.Replace('\\', '/'));
	}
}
