// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the setting, the requests and the stored modules of the per-configuration IntelliSense environments of the Visual Studio generator
/// </summary>
[TestClass]
public class VCIntelliSenseCombinationTests
{
	private static readonly UnrealTargetConfiguration[] s_configurations = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown)];

	private ProjectFileGenerator? _currentGenerator;

	/// <summary>
	/// Saves the current project file generator and clears it, so the matrix includes every configuration
	/// </summary>
	[TestInitialize]
	public void ClearCurrentGenerator()
	{
		_currentGenerator = ProjectFileGenerator.Current;
		ProjectFileGenerator.Current = null;
	}

	/// <summary>
	/// Restores the current project file generator
	/// </summary>
	[TestCleanup]
	public void RestoreCurrentGenerator()
	{
		ProjectFileGenerator.Current = _currentGenerator;
	}

	/// <summary>
	/// Checks that PerConfigurationIntelliSense is false without arguments and true with -PerConfigurationIntelliSense, which the settings use
	/// </summary>
	[TestMethod]
	public void PerConfigurationIntelliSenseIsFalseByDefaultAndTrueWithMinusPerConfigurationIntelliSense()
	{
		VCProjectFileSettings settings = new();
		new CommandLineArguments([]).ApplyTo(settings);
		Assert.IsFalse(settings.PerConfigurationIntelliSense);

		CommandLineArguments arguments = new(["-PerConfigurationIntelliSense"]);
		arguments.ApplyTo(settings);
		Assert.IsTrue(settings.PerConfigurationIntelliSense);
		Assert.IsFalse(arguments.GetUnusedArguments().Any());
	}

	/// <summary>
	/// Checks that Debug, DebugGame and Development are the only default configurations of an editor target
	/// </summary>
	[TestMethod]
	public void IsDefaultConfigurationIsTrueForEditorDebugDebugGameAndDevelopmentOnly()
	{
		AssertDefaultConfigurations(TargetType.Editor, [UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.DebugGame, UnrealTargetConfiguration.Development]);
	}

	/// <summary>
	/// Checks that Development is the only default configuration of a game, client, server and program target
	/// </summary>
	[TestMethod]
	public void IsDefaultConfigurationIsTrueOnlyForDevelopmentOfGameClientServerAndProgram()
	{
		foreach (TargetType targetType in (TargetType[])[TargetType.Game, TargetType.Client, TargetType.Server, TargetType.Program])
		{
			AssertDefaultConfigurations(targetType, [UnrealTargetConfiguration.Development]);
		}
	}

	/// <summary>
	/// Checks that Development is the only default configuration of a target without rules
	/// </summary>
	[TestMethod]
	public void IsDefaultConfigurationIsTrueOnlyForDevelopmentOfATargetWithoutRules()
	{
		AssertDefaultConfigurations(null, [UnrealTargetConfiguration.Development]);
	}

	/// <summary>
	/// Checks that a disabled store creates no request for a project file with an editor and a game target, and has no combination
	/// </summary>
	[TestMethod]
	public void CreateRequestsGivesZeroRequestsAndZeroCombinationsWhenEnabledIsFalse()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		TestProjectFile projectFile = CreateProjectFile(rootDirectory, "A");
		ProjectTarget editor = CreateProjectTarget(rootDirectory, "Editor", TargetType.Editor);
		ProjectTarget game = CreateProjectTarget(rootDirectory, "Game", TargetType.Game);
		projectFile.ProjectTargets.AddRange([editor, game]);
		VCIntelliSenseCombinationStore store = new();

		IReadOnlyList<IntelliSenseCombinationRequest> requests = store.CreateRequests(false, [(projectFile, editor), (projectFile, game)], s_configurations, [BuildHostPlatform.Current.Platform], [], false, new ProjectGenerationContext(true, false), new TestLogger());

		Assert.AreEqual(0, requests.Count);
		Assert.AreEqual(0, store.Combinations.Count);
	}

	/// <summary>
	/// Checks that a project file that two targets name gets the editor Debug, DebugGame and Development requests, then the game Development request, once, with the keys of the base pass in those configurations
	/// </summary>
	[TestMethod]
	public void CreateRequestsGivesEditorDebugDebugGameDevelopmentThenGameDevelopmentOnceForAProjectFileThatTwoTargetsName()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		AssertInconclusiveIfTheHostSdkIsNotValid();
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		TestProjectFile projectFile = CreateProjectFile(rootDirectory, "A");
		ProjectTarget editor = CreateProjectTarget(rootDirectory, "Editor", TargetType.Editor);
		ProjectTarget game = CreateProjectTarget(rootDirectory, "Game", TargetType.Game);
		projectFile.ProjectTargets.AddRange([editor, game]);
		UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
		ProjectGenerationContext generationContext = new(true, false);
		string[] arguments = ["-Game"];

		IReadOnlyList<IntelliSenseCombinationRequest> requests = new VCIntelliSenseCombinationStore().CreateRequests(true, [(projectFile, editor), (projectFile, game)], s_configurations, [hostPlatform], arguments, false, generationContext, new TestLogger());

		TargetKey editorKey = IntelliSenseMergeConsumer.CreateKey(editor, hostPlatform, arguments, false, generationContext);
		TargetKey gameKey = IntelliSenseMergeConsumer.CreateKey(game, hostPlatform, arguments, false, generationContext);
		List<TargetKey> expectedKeys =
		[
			editorKey with { Configuration = UnrealTargetConfiguration.Debug },
			editorKey with { Configuration = UnrealTargetConfiguration.DebugGame },
			editorKey with { Configuration = UnrealTargetConfiguration.Development },
			gameKey with { Configuration = UnrealTargetConfiguration.Development },
		];
		List<TargetKey> actualKeys = [.. requests.Select(x => x.Key)];
		CollectionAssert.AreEqual(expectedKeys, actualKeys);
		Assert.AreEqual(editorKey, requests[2].Key);
		foreach (IntelliSenseCombinationRequest request in requests)
		{
			Assert.AreSame(projectFile, request.ProjectFile);
		}
	}

	/// <summary>
	/// Checks that the Read of the second request before the Read of the first gives the two combinations in request order, with the configurations of their requests
	/// </summary>
	[TestMethod]
	public void ReadOfTheSecondRequestBeforeTheFirstGivesTheCombinationsInRequestOrder()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		AssertInconclusiveIfTheHostSdkIsNotValid();
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		TestProjectFile projectFile = CreateProjectFile(rootDirectory, "A");
		ProjectTarget editor = CreateProjectTarget(rootDirectory, "Editor", TargetType.Editor);
		projectFile.ProjectTargets.Add(editor);
		VCIntelliSenseCombinationStore store = new();
		IReadOnlyList<IntelliSenseCombinationRequest> requests = store.CreateRequests(true, [(projectFile, editor)], s_configurations, [BuildHostPlatform.Current.Platform], [], false, new ProjectGenerationContext(true, false), new TestLogger());
		ProjectTargetRequest<int>[] pipelineRequests =
		[
			new(TestStubTargets.CreateKey("Target", [], []), model => (binary, module) => true, (model, modules) =>
			{
				requests[1].Read(model, modules);
				requests[0].Read(model, modules);
				return modules.Count;
			}),
		];

		IReadOnlyList<ProjectTargetResult<int>> results = Run(CreatePipeline(target), pipelineRequests);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		List<UnrealTargetConfiguration> expectedConfigurations = [requests[0].Key.Configuration, requests[1].Key.Configuration];
		List<UnrealTargetConfiguration> actualConfigurations = [.. store.Combinations.Select(x => x.Configuration)];
		CollectionAssert.AreEqual(expectedConfigurations, actualConfigurations);
		foreach (VCIntelliSenseCombination combination in store.Combinations)
		{
			Assert.AreSame(projectFile, combination.ProjectFile);
			Assert.AreSame(editor, combination.Target);
			Assert.AreEqual(1, combination.Modules.Count);
		}
	}

	/// <summary>
	/// Checks that the modules created from Alpha and Beta hold the values of the module environments that a capturing consumer of the same key receives, their module definitions ALPHA_VALUE and BETA_VALUE in their first forced include, and the one definition and the one undefinition of the toolchain
	/// </summary>
	[TestMethod]
	public void CreateOfAlphaAndBetaCopiesTheirFieldsAndToolchainDefinesOfOneDefinitionAndOneUndefinition()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		Dictionary<string, string> moduleDefinitionNames = new()
		{
			["Alpha"] = "ALPHA_VALUE",
			["Beta"] = "BETA_VALUE",
		};
		Dictionary<string, string[]> moduleRulesStatements = [];
		foreach ((string moduleName, string definitionName) in moduleDefinitionNames)
		{
			moduleRulesStatements[moduleName] = [$"PublicDefinitions.Add(\"{definitionName}=1\");"];
		}
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"])], out _, moduleRulesStatements);
		TargetKey key = TestStubTargets.CreateKey("Target", [], []);
		List<TargetModuleEnvironment> captured = [];
		List<VCIntelliSenseModule> created = [];
		ProjectTargetRequest<int>[] requests =
		[
			new(key, model => (binary, module) => true, (model, modules) =>
			{
				captured.AddRange(modules);
				return modules.Count;
			}),
			new(key, model => (binary, module) => true, (model, modules) =>
			{
				created.AddRange(modules.Select(x => VCIntelliSenseModule.Create(model, x)));
				return modules.Count;
			}),
		];

		IReadOnlyList<ProjectTargetResult<int>> results = Run(CreatePipeline(target), requests);

		Assert.IsTrue(results.All(x => x.Succeeded), $"{results.Select(x => x.ConsumerException).FirstOrDefault(x => x != null)}");
		List<string> expectedNames = ["Alpha", "Beta"];
		List<string> actualNames = [.. created.Select(x => x.Name)];
		CollectionAssert.AreEqual(expectedNames, actualNames);
		Assert.AreEqual(captured.Count, created.Count);
		for (int index = 0; index < created.Count; index++)
		{
			AssertModuleValues(captured[index], created[index]);
			StringAssert.Contains(FileReference.ReadAllText(created[index].ForceIncludeFiles[0]), moduleDefinitionNames[created[index].Name], created[index].Name);
		}
	}

	/// <summary>
	/// Checks that the default configurations of a target type are exactly the given configurations
	/// </summary>
	/// <param name="targetType">The target type, or null for a target without rules</param>
	/// <param name="expected">The default configurations, in enum order</param>
	private static void AssertDefaultConfigurations(TargetType? targetType, UnrealTargetConfiguration[] expected)
	{
		List<UnrealTargetConfiguration> actual = [.. s_configurations.Where(configuration => VCIntelliSenseCombinationStore.IsDefaultConfiguration(targetType, configuration))];
		CollectionAssert.AreEqual(expected, actual, $"{targetType}");
	}

	/// <summary>
	/// Checks that a created module holds every value of a module environment except its definitions, which the IntelliSense environment moves into its first forced include, and the definition and undefinition of the test toolchain
	/// </summary>
	/// <param name="expected">The module environment</param>
	/// <param name="actual">The created module</param>
	private static void AssertModuleValues(TargetModuleEnvironment expected, VCIntelliSenseModule actual)
	{
		UEBuildModuleCPP module = expected.Module;
		CppCompileEnvironment environment = expected.CompileEnvironment;
		Assert.AreEqual(module.Name, actual.Name);
		Assert.AreEqual(module.ModuleDirectory, actual.ModuleDirectory);
		AssertSequence(module.ModuleDirectories.Select(x => x.Location), actual.ModuleDirectories, "ModuleDirectories");
		Assert.AreEqual(module.IntermediateDirectory, actual.IntermediateDirectory);
		AssertSequence(environment.UserIncludePaths, actual.UserIncludePaths, "UserIncludePaths");
		AssertSequence(environment.SystemIncludePaths, actual.SystemIncludePaths, "SystemIncludePaths");
		AssertSequence(environment.ForceIncludeFiles.Select(x => x.Location), actual.ForceIncludeFiles, "ForceIncludeFiles");
		Assert.AreEqual(environment.PrecompiledHeaderIncludeFilename, actual.PrecompiledHeaderIncludeFilename);
		Assert.AreEqual(module.Rules.CppStandard ?? environment.CppStandard, actual.CppStandard);
		Assert.AreEqual(environment.EnableCoroutines, actual.EnableCoroutines);
		string[] expectedDefinitions = [DefiningToolChain.Definition];
		AssertSequence(expectedDefinitions, actual.ToolchainDefines.Definitions, "ToolchainDefines.Definitions");
		string[] expectedUndefinitions = [DefiningToolChain.Undefinition];
		AssertSequence(expectedUndefinitions, actual.ToolchainDefines.Undefinitions, "ToolchainDefines.Undefinitions");
	}

	/// <summary>
	/// Checks that a list holds the expected values in order
	/// </summary>
	/// <typeparam name="T">The type of the values</typeparam>
	/// <param name="expected">The expected values</param>
	/// <param name="actual">The list</param>
	/// <param name="field">The name of the field for the message</param>
	private static void AssertSequence<T>(IEnumerable<T> expected, IReadOnlyList<T> actual, string field)
	{
		Assert.IsTrue(expected.SequenceEqual(actual), $"{field}: {String.Join(", ", actual)}");
	}

	/// <summary>
	/// Ends the test as inconclusive when the engine is installed
	/// </summary>
	private static void AssertInconclusiveIfTheEngineIsInstalled()
	{
		if (Unreal.IsEngineInstalled())
		{
			Assert.Inconclusive("The engine is installed, so InstalledPlatformInfo filters the configurations and platforms");
		}
	}

	/// <summary>
	/// Ends the test as inconclusive when the SDK of the host platform is not valid, because the matrix then has no entry
	/// </summary>
	private static void AssertInconclusiveIfTheHostSdkIsNotValid()
	{
		if (!UEBuildPlatform.TryGetBuildPlatform(BuildHostPlatform.Current.Platform, out UEBuildPlatform? buildPlatform) || buildPlatform.HasRequiredSDKsInstalled() != SDKStatus.Valid)
		{
			Assert.Inconclusive($"The SDK of {BuildHostPlatform.Current.Platform} is not valid on this machine");
		}
	}

	/// <summary>
	/// Creates a project target of a target type on the host platform, with its own rules in a folder of the given name
	/// </summary>
	/// <param name="rootDirectory">The test directory</param>
	/// <param name="name">The name of the target</param>
	/// <param name="targetType">The type of the target rules</param>
	/// <returns>The project target</returns>
	private static ProjectTarget CreateProjectTarget(DirectoryReference rootDirectory, string name, TargetType targetType)
	{
		DirectoryReference targetDirectory = DirectoryReference.Combine(rootDirectory, name);
		TestStubTargets.CreateStubTarget(targetDirectory, [], out TargetRules targetRules);
		targetRules.Type = targetType;
		return new(FileReference.Combine(targetDirectory, "Source", $"{name}.Target.cs"), FileReference.Combine(targetDirectory, $"{name}.vcxproj"), targetRules.ProjectFile, targetRules, [BuildHostPlatform.Current.Platform], (_, _) => targetRules, (_, _, _) => targetRules);
	}

	/// <summary>
	/// Creates a pipeline whose Create returns the given target, with a global step that returns a stub environment and the defining toolchain
	/// </summary>
	/// <param name="target">The target of every key</param>
	/// <returns>The pipeline</returns>
	private static ProjectTargetPipeline CreatePipeline(UEBuildTarget target)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (key, logger) => target,
			CreateGlobalEnvironment = (target, builder, logger) => new(TestStubTargets.CreateGlobalCompileEnvironment(), new DefiningToolChain(logger)),
		};
	}

	/// <summary>
	/// Runs requests with a new builder and no progress callback
	/// </summary>
	/// <param name="pipeline">The pipeline</param>
	/// <param name="requests">The requests</param>
	/// <returns>The results</returns>
	private static IReadOnlyList<ProjectTargetResult<int>> Run(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<int>> requests)
	{
		return pipeline.Run(requests, new NullActionGraphBuilder(new TestLogger()), null, new TestLogger());
	}

	/// <summary>
	/// Creates a test project file in a test directory
	/// </summary>
	/// <param name="rootDirectory">The test directory</param>
	/// <param name="name">The name of the project file</param>
	/// <returns>The project file</returns>
	private static TestProjectFile CreateProjectFile(DirectoryReference rootDirectory, string name)
	{
		return new(FileReference.Combine(rootDirectory, $"{name}.test"));
	}

	/// <summary>
	/// Project file that adds nothing for IntelliSense
	/// </summary>
	/// <param name="projectFilePath">Path to the project file</param>
	private sealed class TestProjectFile(FileReference projectFilePath) : ProjectFile(projectFilePath, projectFilePath.Directory)
	{
		/// <inheritdoc/>
		public override void AddModuleForIntelliSense(UEBuildModuleCPP module, CppCompileEnvironment compileEnvironment)
		{
		}
	}

	/// <summary>
	/// Toolchain whose global arguments hold one definition and one undefinition
	/// </summary>
	/// <param name="logger">Logger for output</param>
	private sealed class DefiningToolChain(ILogger logger) : TestToolChain(logger)
	{
		/// <summary>
		/// The definition of the global arguments
		/// </summary>
		public const string Definition = "TOOLCHAIN_DEFINITION=1";

		/// <summary>
		/// The undefinition of the global arguments
		/// </summary>
		public const string Undefinition = "TOOLCHAIN_UNDEFINITION";

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment)
		{
			return [$"/D{Definition}", $"/U{Undefinition}"];
		}
	}
}
