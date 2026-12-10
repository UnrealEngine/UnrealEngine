// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Runtime.CompilerServices;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests that target rules take their project generation values from a context that is fixed when the rules are created
/// </summary>
[TestClass]
public class ProjectGenerationContextTests
{
	/// <summary>
	/// Saves the project generation statics that the tests change
	/// </summary>
	[TestInitialize]
	public void SaveStatics()
	{
		_generateProjectFiles = ProjectFileGenerator.GenerateProjectFiles;
		_current = ProjectFileGenerator.Current;
	}

	/// <summary>
	/// Restores the project generation statics that the tests change
	/// </summary>
	[TestCleanup]
	public void RestoreStatics()
	{
		ProjectFileGenerator.GenerateProjectFiles = _generateProjectFiles;
		ProjectFileGenerator.Current = _current;
	}

	/// <summary>
	/// Checks that target rules created with a context get both values of the context while the statics give the opposite values
	/// </summary>
	/// <param name="generateProjectFiles">GenerateProjectFiles of the context, the opposite of the static</param>
	/// <param name="shouldTargetRulesTogglePlugins">ShouldTargetRulesTogglePlugins of the context</param>
	/// <param name="currentGeneratorType">Type of the current generator that, with the static, gives the opposite plugin toggle, or null for no current generator</param>
	[TestMethod]
	[DataRow(false, false, typeof(VCProjectFileGenerator))]
	[DataRow(false, true, typeof(VProjectFileGenerator))]
	[DataRow(true, false, null)]
	[DataRow(true, true, typeof(VProjectFileGenerator))]
	public void TestRulesWithContextGetValuesOfContextWhenStaticsGiveOppositeValues(bool generateProjectFiles, bool shouldTargetRulesTogglePlugins, Type? currentGeneratorType)
	{
		RunWithTestProject((rulesAssembly, projectFile) =>
		{
			ProjectFileGenerator.GenerateProjectFiles = !generateProjectFiles;
			ProjectFileGenerator.Current = CreateGenerator(currentGeneratorType);

			TargetRules rules = CreateRules(rulesAssembly, projectFile, new(generateProjectFiles, shouldTargetRulesTogglePlugins));

			Assert.AreEqual(generateProjectFiles, rules.bGenerateProjectFiles);
			Assert.AreEqual(shouldTargetRulesTogglePlugins, rules.bShouldTargetRulesTogglePlugins);
		});
	}

	/// <summary>
	/// Checks that target rules created without a context get the values that the statics give at creation, and keep them after the statics change to give the opposite values
	/// </summary>
	/// <param name="generateProjectFiles">Value of the static at creation</param>
	/// <param name="currentGeneratorType">Type of the current generator at creation, or null for no current generator</param>
	/// <param name="expectedTogglePlugins">Plugin toggle that the statics give at creation</param>
	/// <param name="laterGeneratorType">Type of the current generator after creation that, with the opposite static, gives the opposite plugin toggle, or null for no current generator</param>
	[TestMethod]
	[DataRow(false, null, true, typeof(VProjectFileGenerator))]
	[DataRow(true, null, false, null)]
	[DataRow(false, typeof(VProjectFileGenerator), false, typeof(VCProjectFileGenerator))]
	[DataRow(true, typeof(VProjectFileGenerator), false, null)]
	[DataRow(false, typeof(VCProjectFileGenerator), false, typeof(VCProjectFileGenerator))]
	[DataRow(true, typeof(VCProjectFileGenerator), true, typeof(VProjectFileGenerator))]
	public void TestRulesWithoutContextKeepValuesOfStaticsAtCreation(bool generateProjectFiles, Type? currentGeneratorType, bool expectedTogglePlugins, Type? laterGeneratorType)
	{
		RunWithTestProject((rulesAssembly, projectFile) =>
		{
			ProjectFileGenerator.GenerateProjectFiles = generateProjectFiles;
			ProjectFileGenerator.Current = CreateGenerator(currentGeneratorType);

			TargetRules rules = CreateRules(rulesAssembly, projectFile);

			ProjectFileGenerator.GenerateProjectFiles = !generateProjectFiles;
			ProjectFileGenerator.Current = CreateGenerator(laterGeneratorType);

			Assert.AreEqual(generateProjectFiles, rules.bGenerateProjectFiles);
			Assert.AreEqual(expectedTogglePlugins, rules.bShouldTargetRulesTogglePlugins);
		});
	}

	/// <summary>
	/// Checks that the context of a generator generates project files and toggles plugins as the generator does
	/// </summary>
	/// <param name="generatorType">Type of the generator</param>
	[TestMethod]
	[DataRow(typeof(VCProjectFileGenerator))]
	[DataRow(typeof(VProjectFileGenerator))]
	public void TestGeneratorContextGeneratesProjectFilesWithPluginToggleOfGenerator(Type generatorType)
	{
		ProjectFileGenerator.GenerateProjectFiles = true;
		ProjectFileGenerator generator = (ProjectFileGenerator)RuntimeHelpers.GetUninitializedObject(generatorType);

		ProjectGenerationContext generationContext = generator.GenerationContext;

		Assert.IsTrue(generationContext.GenerateProjectFiles);
		Assert.AreEqual(generator.ShouldTargetRulesTogglePlugins(), generationContext.ShouldTargetRulesTogglePlugins);
	}

	private const string TargetName = "TestStub";

	private bool _generateProjectFiles;

	private ProjectFileGenerator? _current;

	/// <summary>
	/// Runs a test against the rules assembly of a temporary project with a game target
	/// </summary>
	/// <param name="test">Test to run, given the rules assembly and the project file</param>
	private static void RunWithTestProject(Action<RulesAssembly, FileReference> test)
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(DirectoryReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), "Source").FullName);
		using SafeTestFile targetFile = new(FileReference.ReadAllText(FileReference.Combine(TestDirs.Stubs, "TargetStubs", "TestStub.Target.ubttest")), $"{TargetName}.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile projectFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(projectFile, TargetName, false, false, false, null, false, new TestLogger());
		test(rulesAssembly, projectFile);
	}

	/// <summary>
	/// Creates the target rules of the game target with a project generation context
	/// </summary>
	/// <param name="rulesAssembly">Rules assembly of the test project</param>
	/// <param name="projectFile">The test project</param>
	/// <param name="generationContext">Project generation context of the target</param>
	/// <returns>The target rules</returns>
	private static TargetRules CreateRules(RulesAssembly rulesAssembly, FileReference projectFile, ProjectGenerationContext generationContext)
	{
		return rulesAssembly.CreateTargetRules(TargetName, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, projectFile, null, new TestLogger(), false, TargetRulesValidationOptions.ValidateTargetAndSDK, UnrealIntermediateEnvironment.Default, generationContext);
	}

	/// <summary>
	/// Creates the target rules of the game target through the public overload, without a project generation context
	/// </summary>
	/// <param name="rulesAssembly">Rules assembly of the test project</param>
	/// <param name="projectFile">The test project</param>
	/// <returns>The target rules</returns>
	private static TargetRules CreateRules(RulesAssembly rulesAssembly, FileReference projectFile)
	{
		return rulesAssembly.CreateTargetRules(TargetName, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, projectFile, null, new TestLogger());
	}

	/// <summary>
	/// Creates a generator without running its constructor
	/// </summary>
	/// <param name="generatorType">Type of the generator, or null for none</param>
	/// <returns>The generator, or null</returns>
	private static ProjectFileGenerator? CreateGenerator(Type? generatorType)
	{
		return generatorType == null ? null : (ProjectFileGenerator)RuntimeHelpers.GetUninitializedObject(generatorType);
	}
}
