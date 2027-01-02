// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests what targets that build a module's tests share with each other: the executable of a module, and the module manifest of a family
/// </summary>
[TestClass]
[DoNotParallelize]
public class ModuleTestsExecutableTests
{
	/// <summary>
	/// The test mode from before the test, put back after it
	/// </summary>
	private bool _wasInTestMode;

	/// <summary>
	/// Turns on test mode, as only test mode takes the name of a module for a target
	/// </summary>
	[TestInitialize]
	public void EnterTestMode()
	{
		_wasInTestMode = TestModuleRules.InTestMode;
		TestModuleRules.InTestMode = true;
	}

	/// <summary>
	/// Puts test mode back to what it was
	/// </summary>
	[TestCleanup]
	public void LeaveTestMode()
	{
		TestModuleRules.InTestMode = _wasInTestMode;
	}

	/// <summary>
	/// The families of a module's test program write the same executable. The link's command line only names its response file, and virtual paths
	/// hide the folders above the configuration folder, so the path below that folder has to name the family. The last folder is the configuration.
	/// </summary>
	[TestMethod]
	public void TestFamiliesLinkFromTheirOwnFolder()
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

	/// <summary>
	/// The test programs of a family share one module manifest, and its entries only survive another program's build when both have the same build id
	/// </summary>
	[TestMethod]
	public void TestFamilySharesOneBuildId()
	{
		SkipIfVersionFileSetsBuildId();

		Assert.AreEqual("ModuleTests", GetBuildId("Curves"));
		Assert.AreEqual("ModuleTests", GetBuildId("Cbor"));
		Assert.AreEqual("EditorModuleTests", GetBuildId("Curves", "-CompileAgainstEditor"));

		// Modules of another build environment are built differently, so their manifests must not match
		Assert.AreNotEqual("ModuleTests", GetBuildId("Curves", "-UniqueBuildEnvironment"));
	}

	/// <summary>
	/// Replacing the module manifests needs a new build id for every build, also for a module's test program, as it has to hide the old manifests
	/// </summary>
	[TestMethod]
	public void TestReplacedManifestsGetANewBuildId()
	{
		SkipIfVersionFileSetsBuildId();

		string? first = GetBuildId("Curves", "-ReplaceModuleManifests");
		string? second = GetBuildId("Curves", "-ReplaceModuleManifests");

		Assert.IsFalse(String.IsNullOrEmpty(first));
		Assert.AreNotEqual(first, second);
	}

	/// <summary>
	/// Skips the test when the engine's version file has a build id or is from a formal build, as every target then uses the same id
	/// </summary>
	private static void SkipIfVersionFileSetsBuildId()
	{
		if (BuildVersion.TryRead(BuildVersion.GetDefaultFileName(), out BuildVersion? version)
			&& (!String.IsNullOrEmpty(version.BuildId) || (version.Changelist != 0 && version.IsPromotedBuild)))
		{
			Assert.Inconclusive("The engine's version file sets the build id");
		}
	}

	/// <summary>
	/// Gets the build id of the target that builds the tests of a module
	/// </summary>
	/// <param name="moduleName">Name of the module</param>
	/// <param name="arguments">Command line arguments of the target</param>
	/// <returns>The build id, or null or an empty string if the target has none</returns>
	private static string? GetBuildId(string moduleName, params string[] arguments)
		=> CreateTarget(moduleName, arguments).PrepareReceipt(new TestToolChain(new TestLogger()), [], []).Version.BuildId;

	/// <summary>
	/// Creates the executable of the target that builds the tests of the Curves module
	/// </summary>
	/// <param name="arguments">Command line arguments of the target</param>
	/// <returns>The executable</returns>
	private static UEBuildBinary CreateExecutable(params string[] arguments)
	{
		UEBuildTarget target = CreateTarget("Curves", arguments);
		target.SetupBinaries(new TestLogger());
		return target.Binaries[0];
	}

	/// <summary>
	/// Creates the target that builds the tests of a module
	/// </summary>
	/// <param name="moduleName">Name of the module</param>
	/// <param name="arguments">Command line arguments of the target</param>
	/// <returns>The target, without its binaries</returns>
	private static UEBuildTarget CreateTarget(string moduleName, params string[] arguments)
	{
		TestLogger logger = new();
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(null, moduleName, false, false, false, null, false, logger);
		TargetRules rules = rulesAssembly.CreateTargetRules(moduleName, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, null, new CommandLineArguments(arguments), logger, isTestTarget: true);
		return new(new TargetDescriptor(null, rules.Name, rules.Platform, rules.Configuration, new UnrealArchitectures(UnrealArch.X64), null), new ReadOnlyTargetRules(rules), rulesAssembly);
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
