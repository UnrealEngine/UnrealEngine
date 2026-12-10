// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;
using UnrealBuildTool.XcodeProjectXcconfig;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the object IDs that the Xcode generator writes, the targets of its IntelliSense pass and the native info that the pass gives its projects
/// </summary>
[TestClass]
public class XcodeProjectFileGeneratorTests
{
	/// <summary>
	/// Saves the process-wide Xcode settings that the generator constructor and ConfigureProjectFileGeneration set
	/// </summary>
	[TestInitialize]
	public void SaveXcodeSettings()
	{
		_xcodePlatforms = [.. XcodeProjectFileGenerator.XcodePlatforms];
		_workspacePlatforms = XcodeProjectFileGenerator.WorkspacePlatforms;
		_workspacePlatformValues = [.. XcodeProjectFileGenerator.WorkspacePlatforms];
		_generateRunOnlyProject = XcodeProjectFileGenerator.GenerateRunOnlyProject;
		_singleGameProject = XcodeProjectFileGenerator.SingleGameProject;
	}

	/// <summary>
	/// Restores the process-wide Xcode settings that the generator constructor and ConfigureProjectFileGeneration set
	/// </summary>
	[TestCleanup]
	public void RestoreXcodeSettings()
	{
		XcodeProjectFileGenerator.XcodePlatforms.Clear();
		XcodeProjectFileGenerator.XcodePlatforms.AddRange(_xcodePlatforms);
		_workspacePlatforms.Clear();
		_workspacePlatforms.AddRange(_workspacePlatformValues);
		XcodeProjectFileGenerator.WorkspacePlatforms = _workspacePlatforms;
		XcodeProjectFileGenerator.GenerateRunOnlyProject = _generateRunOnlyProject;
		XcodeProjectFileGenerator.SingleGameProject = _singleGameProject;
	}

	/// <summary>
	/// Checks that a project gets the same IDs, in the same order, every time
	/// </summary>
	[TestMethod]
	public void TestStableGuidsRepeatForProject()
	{
		string[] first = MakeGuids(s_projectA, 3);
		string[] second = MakeGuids(s_projectA, 3);

		Assert.IsTrue(first.SequenceEqual(second));
		Assert.AreEqual(3, first.Distinct().Count());
		Assert.IsTrue(first.All(x => x.Length == 24 && x.All(c => Uri.IsHexDigit(c) && !Char.IsLower(c))));
	}

	/// <summary>
	/// Checks that two projects get different IDs
	/// </summary>
	[TestMethod]
	public void TestStableGuidsDifferBetweenProjects()
	{
		Assert.IsFalse(MakeGuids(s_projectA, 3).Intersect(MakeGuids(s_projectB, 3)).Any());
	}

	/// <summary>
	/// Checks that ending a nested scope continues the IDs of the outer project
	/// </summary>
	[TestMethod]
	public void TestNestedStableGuidsRestoreOuterProject()
	{
		string[] expected = MakeGuids(s_projectA, 2);
		string first;
		string second;
		using (XcodeProjectFileGenerator.BeginStableXcodeGuids(s_projectA))
		{
			first = XcodeProjectFileGenerator.MakeXcodeGuid();
			MakeGuids(s_projectB, 1);
			second = XcodeProjectFileGenerator.MakeXcodeGuid();
		}

		Assert.AreEqual(expected[0], first);
		Assert.AreEqual(expected[1], second);
	}

	/// <summary>
	/// Checks that with -NoIntellisense and -Platforms=IOS the IntelliSense pass creates only IOS targets without module compile environments, and that the TargetModel hook still gives the project the frameworks, the bundles and the $(BinaryOutputDir) dylibs of Beta, Alpha and Gamma for the platform of the stub target, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void NoIntellisenseAndPlatformsIOSCreateOnlyIOSTargetsWithoutModuleCompileEnvironmentsAndTheHookStillGivesNativeInfo()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateNativeInfoTarget(testRootDirectory, out TargetRules targetRules);
		TestXcodeProjectFileGenerator generator = new();
		generator.Configure(["-NoIntellisense", $"-Platforms={UnrealTargetPlatform.IOS}"]);
		XcodeProjectFile projectFile = generator.AddProjectFile(testRootDirectory, s_targetNames[0], s_targetNames[0], targetRules);

		RunHook(generator, target, s_targetNames[0], projectFile);

		Assert.IsTrue(generator.ShouldGenerateIntelliSenseData());
		Assert.IsFalse(generator.ShouldGenerateIntelliSenseCompileEnvironments());
		List<UnrealTargetPlatform> expectedPlatforms = [UnrealTargetPlatform.IOS];
		CollectionAssert.AreEqual(expectedPlatforms, generator.IntelliSensePlatforms);
		AssertNativeInfoOfBetaAlphaThenGamma(projectFile.GetNativeTargetInfo(target.Platform));
	}

	/// <summary>
	/// Checks that with -NoIntellisense and -Platforms=Mac the IntelliSense pass creates only Mac targets, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void NoIntellisenseAndPlatformsMacCreateOnlyMacTargets()
	{
		TestXcodeProjectFileGenerator generator = new();

		generator.Configure(["-NoIntellisense", $"-Platforms={UnrealTargetPlatform.Mac}"]);

		List<UnrealTargetPlatform> expectedPlatforms = [UnrealTargetPlatform.Mac];
		CollectionAssert.AreEqual(expectedPlatforms, generator.IntelliSensePlatforms);
	}

	/// <summary>
	/// Checks that with -NoIntellisense and -Platforms=TVOS the IntelliSense pass creates no targets, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void NoIntellisenseAndPlatformsTVOSCreateNoTargets()
	{
		TestXcodeProjectFileGenerator generator = new();

		generator.Configure(["-NoIntellisense", $"-Platforms={UnrealTargetPlatform.TVOS}"]);

		Assert.AreEqual(0, generator.IntelliSensePlatforms.Count);
	}

	/// <summary>
	/// Checks that with -Intellisense and -Platforms=IOS the IntelliSense pass creates Mac and IOS targets with module compile environments, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void IntellisenseAndPlatformsIOSCreateMacAndIOSTargetsWithModuleCompileEnvironments()
	{
		TestXcodeProjectFileGenerator generator = new();

		generator.Configure(["-Intellisense", $"-Platforms={UnrealTargetPlatform.IOS}"]);

		Assert.IsTrue(generator.ShouldGenerateIntelliSenseData());
		Assert.IsTrue(generator.ShouldGenerateIntelliSenseCompileEnvironments());
		List<UnrealTargetPlatform> expectedPlatforms = [UnrealTargetPlatform.Mac, UnrealTargetPlatform.IOS];
		CollectionAssert.AreEqual(expectedPlatforms, generator.IntelliSensePlatforms);
	}

	/// <summary>
	/// Checks that with -NoIntellisense, -Platforms=IOS and SingleTargetName set to TestTarget0 the IntelliSense pass creates only TestTarget0 and not the UnrealGame target that discovery keeps, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void NoIntellisenseAndPlatformsIOSAndSingleTargetNameTestTarget0CreateOnlyTestTarget0AndNotUnrealGame()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		TestXcodeProjectFileGenerator generator = new() { SingleTargetName = s_targetNames[0] };
		generator.Configure(["-NoIntellisense", $"-Platforms={UnrealTargetPlatform.IOS}"]);
		List<(ProjectFile, ProjectTarget)> targets = AddSingleTargetAndEngineTarget(testRootDirectory, generator);

		List<(ProjectFile, ProjectTarget)> intelliSenseTargets = generator.GetIntelliSenseTargets(targets);

		List<string> expectedNames = [s_targetNames[0]];
		CollectionAssert.AreEqual(expectedNames, intelliSenseTargets.Select(x => x.Item2.Name).ToList());
	}

	/// <summary>
	/// Checks that with -Intellisense, -Platforms=IOS and SingleTargetName set to TestTarget0 the IntelliSense pass creates TestTarget0 and the UnrealGame target that discovery keeps, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void IntellisenseAndPlatformsIOSAndSingleTargetNameTestTarget0CreateTestTarget0AndUnrealGame()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		TestXcodeProjectFileGenerator generator = new() { SingleTargetName = s_targetNames[0] };
		generator.Configure(["-Intellisense", $"-Platforms={UnrealTargetPlatform.IOS}"]);
		List<(ProjectFile, ProjectTarget)> targets = AddSingleTargetAndEngineTarget(testRootDirectory, generator);

		List<(ProjectFile, ProjectTarget)> intelliSenseTargets = generator.GetIntelliSenseTargets(targets);

		List<string> expectedNames = [s_targetNames[0], generator.EngineProjectFileNameBase];
		CollectionAssert.AreEqual(expectedNames, intelliSenseTargets.Select(x => x.Item2.Name).ToList());
	}

	/// <summary>
	/// Checks that the TargetModel hook gives the project of a target the frameworks, the bundles and the $(BinaryOutputDir) dylibs of Beta, Alpha and Gamma in binary then module order, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void TargetModelHookGivesTheProjectTheFrameworksBundlesAndBinaryOutputDirDylibsOfBetaAlphaThenGamma()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateNativeInfoTarget(testRootDirectory, out TargetRules targetRules);
		TestXcodeProjectFileGenerator generator = new();
		XcodeProjectFile projectFile = generator.AddProjectFile(testRootDirectory, s_targetNames[0], s_targetNames[0], targetRules);

		RunHook(generator, target, s_targetNames[0], projectFile);

		AssertNativeInfoOfBetaAlphaThenGamma(projectFile.GetNativeTargetInfo(target.Platform));
	}

	/// <summary>
	/// Checks that the TargetModel hook gives native info to the code project of a target and none to a content only project that shares the target, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void TargetModelHookGivesNativeInfoToTheCodeProjectAndNoneToTheContentOnlyProjectOfOneTarget()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateNativeInfoTarget(testRootDirectory, out TargetRules targetRules);
		TestXcodeProjectFileGenerator generator = new();
		XcodeProjectFile contentOnlyProjectFile = generator.AddProjectFile(testRootDirectory, "ContentOnly", s_targetNames[0], targetRules);
		contentOnlyProjectFile.IsContentOnlyProject = true;
		XcodeProjectFile codeProjectFile = generator.AddProjectFile(testRootDirectory, s_targetNames[0], s_targetNames[0], targetRules);

		RunHook(generator, target, s_targetNames[0], contentOnlyProjectFile);

		AssertNativeInfoOfBetaAlphaThenGamma(codeProjectFile.GetNativeTargetInfo(target.Platform));
		Assert.IsNull(contentOnlyProjectFile.GetNativeTargetInfo(target.Platform));
	}

	/// <summary>
	/// Checks that with SingleTargetName set to the upper case name of TestTarget0 the TargetModel hook gives native info to the project of TestTarget0 and none to the project of TestTarget1, on a host other than Windows
	/// </summary>
	[TestMethod]
	[OSCondition(OperatingSystems.Linux | OperatingSystems.OSX)]
	public void TargetModelHookGivesNativeInfoOnlyToTestTarget0WhenSingleTargetNameIsItsUpperCaseName()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateNativeInfoTarget(testRootDirectory, out TargetRules targetRules);
		TestXcodeProjectFileGenerator generator = new() { SingleTargetName = s_targetNames[0].ToUpperInvariant() };
		XcodeProjectFile[] projectFiles = [.. s_targetNames.Select(name => generator.AddProjectFile(testRootDirectory, name, name, targetRules))];

		for (int index = 0; index < s_targetNames.Length; index++)
		{
			RunHook(generator, target, s_targetNames[index], projectFiles[index]);
		}

		AssertNativeInfoOfBetaAlphaThenGamma(projectFiles[0].GetNativeTargetInfo(target.Platform));
		Assert.IsNull(projectFiles[1].GetNativeTargetInfo(target.Platform));
	}

	private static readonly FileReference s_projectA = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "A.xcodeproj");
	private static readonly FileReference s_projectB = FileReference.Combine(Unreal.EngineDirectory, "Intermediate", "ProjectFiles", "B.xcodeproj");
	private static readonly FileReference s_gameProject = new("/NotARealPath/Game/Game.uproject");
	private static readonly string[] s_targetNames = ["TestTarget0", "TestTarget1"];
	private static readonly (UEBuildBinaryType Type, string[] ModuleNames)[] s_nativeInfoBinaries = [(UEBuildBinaryType.DynamicLinkLibrary, ["Beta", "Alpha"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Gamma"])];
	private static readonly string[] s_nativeInfoModuleNames = [.. s_nativeInfoBinaries.SelectMany(x => x.ModuleNames)];

	private List<UnrealTargetPlatform> _xcodePlatforms = [];
	private List<UnrealTargetPlatform?> _workspacePlatforms = [];
	private List<UnrealTargetPlatform?> _workspacePlatformValues = [];
	private bool _generateRunOnlyProject;
	private FileReference? _singleGameProject;

	/// <summary>
	/// Creates a stub target whose modules each add a framework, a bundle, a $(BinaryOutputDir) dylib, a $(TargetOutputDir) dylib and a $(BinaryOutputDir) text file
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="targetRules">Receives the rules of the target</param>
	/// <returns>The target</returns>
	private static UEBuildTarget CreateNativeInfoTarget(SafeTestDirectory testRootDirectory, out TargetRules targetRules)
	{
		Dictionary<string, string[]> moduleRulesStatements = s_nativeInfoModuleNames.ToDictionary(x => x, moduleName => (string[])
		[
			$"PublicAdditionalFrameworks.Add(new Framework(\"{GetFrameworkName(moduleName)}\", \"{GetFrameworkName(moduleName)}.framework\"));",
			$"AdditionalBundleResources.Add(new BundleResource(\"{GetBundlePath(moduleName)}\"));",
			$"RuntimeDependencies.Add(\"{GetDylibPath(moduleName)}\", \"lib{moduleName}.dylib\");",
			$"RuntimeDependencies.Add(\"$(TargetOutputDir)/lib{moduleName}.dylib\", \"lib{moduleName}.dylib\");",
			$"RuntimeDependencies.Add(\"$(BinaryOutputDir)/{moduleName}.txt\", \"{moduleName}.txt\");",
		]);
		return TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), s_nativeInfoBinaries, out targetRules, moduleRulesStatements);
	}

	/// <summary>
	/// Adds a project for TestTarget0 and one for the UnrealGame target that discovery keeps for SingleTargetName, both supporting IOS
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="generator">The generator that receives the project files</param>
	/// <returns>The project file and target of each project, TestTarget0 first</returns>
	private static List<(ProjectFile, ProjectTarget)> AddSingleTargetAndEngineTarget(SafeTestDirectory testRootDirectory, TestXcodeProjectFileGenerator generator)
	{
		TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out TargetRules targetRules);
		string[] targetNames = [s_targetNames[0], generator.EngineProjectFileNameBase];
		return [.. targetNames.Select(name => generator.AddProjectFile(testRootDirectory, name, name, targetRules, [UnrealTargetPlatform.IOS])).Select(x => ((ProjectFile)x, (ProjectTarget)x.ProjectTargets[0]))];
	}

	/// <summary>
	/// Gets the name of the framework that a module of the native info target adds
	/// </summary>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The framework name</returns>
	private static string GetFrameworkName(string moduleName) => $"{moduleName}Framework";

	/// <summary>
	/// Gets the resource path of the bundle that a module of the native info target adds
	/// </summary>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The resource path</returns>
	private static string GetBundlePath(string moduleName) => $"{moduleName}Bundle.bundle";

	/// <summary>
	/// Gets the path of the $(BinaryOutputDir) dylib that a module of the native info target adds
	/// </summary>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The runtime dependency path</returns>
	private static string GetDylibPath(string moduleName) => $"$(BinaryOutputDir)/lib{moduleName}.dylib";

	/// <summary>
	/// Runs one IntelliSense request without a module map for a target name, as the run-only project does, and calls the TargetModel hook of a generator from it
	/// </summary>
	/// <param name="generator">The generator whose hook runs</param>
	/// <param name="target">The target that the pipeline creates</param>
	/// <param name="targetName">The target name of the key</param>
	/// <param name="requestProjectFile">The project file of the request</param>
	private static void RunHook(TestXcodeProjectFileGenerator generator, UEBuildTarget target, string targetName, ProjectFile requestProjectFile)
	{
		ILogger logger = new TestLogger();
		ProjectTargetPipeline pipeline = new(new CommandLineArguments([]))
		{
			CreateTarget = (_, _) => target,
			CreateGlobalEnvironment = (_, _, toolChainLogger) => new(TestStubTargets.CreateGlobalCompileEnvironment(), new TestToolChain(toolChainLogger)),
		};
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.CreateRequest(requestProjectFile, TestStubTargets.CreateKey(targetName, [], []), null, (model, modules) => generator.AddTarget(model, modules, logger))];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = pipeline.Run(requests, new NullActionGraphBuilder(logger), null, logger);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].CreateException}{results[0].ConsumerException}");
	}

	/// <summary>
	/// Checks that native info holds the frameworks, the bundles and the $(BinaryOutputDir) dylibs of Beta, Alpha and Gamma, in binary then module order
	/// </summary>
	/// <param name="nativeTargetInfo">The native info of a project</param>
	private static void AssertNativeInfoOfBetaAlphaThenGamma(XcodeNativeTargetInfo? nativeTargetInfo)
	{
		Assert.IsNotNull(nativeTargetInfo);
		CollectionAssert.AreEqual(s_nativeInfoModuleNames.Select(GetFrameworkName).ToList(), nativeTargetInfo.Frameworks?.Select(x => x.Name).ToList());
		CollectionAssert.AreEqual(s_nativeInfoModuleNames.Select(GetBundlePath).ToList(), nativeTargetInfo.Bundles?.Select(x => x.ResourcePath).ToList());
		CollectionAssert.AreEqual(s_nativeInfoModuleNames.Select(GetDylibPath).ToList(), nativeTargetInfo.Dylibs?.Select(x => x.Path).ToList());
	}

	/// <summary>
	/// Makes the first IDs of a project.
	/// </summary>
	/// <param name="projectFile">Project whose IDs to make</param>
	/// <param name="count">Number of IDs to make</param>
	/// <returns>The IDs in the order they were made</returns>
	private static string[] MakeGuids(FileReference projectFile, int count)
	{
		using IDisposable scope = XcodeProjectFileGenerator.BeginStableXcodeGuids(projectFile);
		return [.. Enumerable.Range(0, count).Select(_ => XcodeProjectFileGenerator.MakeXcodeGuid())];
	}

	/// <summary>
	/// Xcode generator for a game project that does not exist, which applies arguments and exposes its IntelliSense platforms, its project files and its TargetModel hook
	/// </summary>
	private sealed class TestXcodeProjectFileGenerator()
		: XcodeProjectFileGenerator(s_gameProject, new CSharpProjectCache(NullLogger.Instance), new CommandLineArguments([]))
	{
		/// <summary>
		/// The platforms of the IntelliSense pass
		/// </summary>
		public List<UnrealTargetPlatform> IntelliSensePlatforms => GetIntelliSensePlatforms();

		/// <summary>
		/// Applies the arguments as project file generation does
		/// </summary>
		/// <param name="arguments">The command-line arguments</param>
		public void Configure(string[] arguments)
		{
			bool includeAllPlatforms = false;
			ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, NullLogger.Instance);
		}

		/// <summary>
		/// Adds a generated Xcode project file whose only target is an engine target
		/// </summary>
		/// <param name="testRootDirectory">The test directory</param>
		/// <param name="projectName">The name of the project file</param>
		/// <param name="targetName">The name of the target</param>
		/// <param name="targetRules">The rules of the target</param>
		/// <param name="supportedPlatforms">The supported platforms of the target, or null for the platform of its rules</param>
		/// <returns>The project file</returns>
		public XcodeProjectFile AddProjectFile(SafeTestDirectory testRootDirectory, string projectName, string targetName, TargetRules targetRules, UnrealTargetPlatform[]? supportedPlatforms = null)
		{
			DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
			XcodeProjectFile projectFile = new(FileReference.Combine(rootDirectory, $"{projectName}.xcodeproj"), rootDirectory, false, false, "", "", MakeProjectPerTarget, null);
			projectFile.ProjectTargets.Add(new ProjectTarget(FileReference.Combine(rootDirectory, "Source", $"{targetName}.Target.cs"), projectFile.ProjectFilePath, null, targetRules, supportedPlatforms ?? [targetRules.Platform], (_, _) => targetRules, (_, _, _) => targetRules));
			GeneratedProjectFiles.Add(projectFile);
			return projectFile;
		}

		/// <summary>
		/// Calls the TargetModel hook
		/// </summary>
		/// <param name="model">The model of the created target</param>
		/// <param name="modules">The module environments of the target</param>
		/// <param name="logger">Logger for output</param>
		public void AddTarget(TargetModel model, IReadOnlyList<TargetModuleEnvironment> modules, ILogger logger)
		{
			AddTargetForIntellisense(model, modules, logger);
		}
	}
}
