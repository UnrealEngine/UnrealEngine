// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the keys, the requests and the merge of the IntelliSense pass
/// </summary>
[TestClass]
public class IntelliSenseMergeConsumerTests
{
	private int _globalStepCount;

	/// <summary>
	/// Checks that the key of an Editor target holds -precompile, then -Game
	/// </summary>
	[TestMethod]
	public void CreateKeyGivesPrecompileThenMinusGameForAnEditorTarget()
	{
		AssertKeyArguments(TargetType.Editor, ["-precompile", "-Game"]);
	}

	/// <summary>
	/// Checks that the key of a Program target holds only -Game
	/// </summary>
	[TestMethod]
	public void CreateKeyGivesOnlyMinusGameForAProgramTarget()
	{
		AssertKeyArguments(TargetType.Program, ["-Game"]);
	}

	/// <summary>
	/// Checks that the key of a Win64 Editor target holds its project and name, Win64, Development, the active Win64 architectures, the GenerateProjectFiles environments, a skipped rules compile, precompiled modules and the generation context
	/// </summary>
	[TestMethod]
	public void CreateKeyGivesWin64DevelopmentAndGenerateProjectFilesValuesForAnEditorTarget()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget target = CreateProjectTarget(testRootDirectory, TargetType.Editor);
		ProjectGenerationContext generationContext = new(true, false);

		TargetKey key = IntelliSenseMergeConsumer.CreateKey(target, UnrealTargetPlatform.Win64, ["-Game"], true, generationContext);

		Assert.AreEqual(0, key.UsedArgumentIndices.Count);
		Assert.IsNotNull(key.ProjectFile);
		Assert.AreEqual(target.UnrealProjectFilePath, key.ProjectFile);
		Assert.AreEqual(target.Name, key.TargetName);
		Assert.AreEqual(UnrealTargetPlatform.Win64, key.Platform);
		Assert.AreEqual(UnrealTargetConfiguration.Development, key.Configuration);
		Assert.AreEqual(UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.Win64).ActiveArchitectures(target.UnrealProjectFilePath, target.Name).ToString(), key.Architectures.ToString());
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.DescriptorIntermediateEnvironment);
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.RulesIntermediateEnvironment);
		Assert.IsTrue(key.SkipRulesCompile);
		Assert.IsTrue(key.UsePrecompiled);
		Assert.AreSame(generationContext, key.GenerationContext);
	}

	/// <summary>
	/// Checks that a result with Gamma, Alpha and Beta adds them to its project file in the order of their intermediate directories
	/// </summary>
	[TestMethod]
	public void MergeAddsAlphaBetaGammaInIntermediateDirectoryOrderForModulesGammaAlphaBeta()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Gamma", "Alpha", "Beta"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		List<TargetModuleEnvironment> modules = [.. ((string[])["Gamma", "Alpha", "Beta"]).Select(name => new TargetModuleEnvironment(target.Binaries[0], GetModule(target, name), TestStubTargets.CreateGlobalCompileEnvironment()))];
		ProjectTargetRequest<IntelliSenseTargetModules> request = IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), null, (_, _) => { });

		IntelliSenseMergeConsumer.Merge([new(request, new(projectA, modules), null, null)], new CapturingLogger());

		List<string> expected = ["Alpha", "Beta", "Gamma"];
		CollectionAssert.AreEqual(expected, projectA.ModuleNames);
	}

	/// <summary>
	/// Checks that two requests of one key for project files A and B create one target, and that the merge gives Alpha and Gamma to A and Beta to B
	/// </summary>
	[TestMethod]
	public void MergeGivesAlphaAndGammaToProjectAAndBetaToProjectBForTwoRequestsOfOneKeyWithOneCreate()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta", "Gamma"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		TestProjectFile projectB = CreateProjectFile(testRootDirectory, "B");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new()
		{
			[GetModule(target, "Alpha").RulesFile] = projectA,
			[GetModule(target, "Beta").RulesFile] = projectB,
			[GetModule(target, "Gamma").RulesFile] = projectA,
		};
		int createCount = 0;
		ProjectTargetPipeline pipeline = CreatePipeline(key =>
		{
			Interlocked.Increment(ref createCount);
			return target;
		});
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (_, _) => { }),
			IntelliSenseMergeConsumer.CreateRequest(projectB, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (_, _) => { }),
		];

		IntelliSenseMergeConsumer.Merge(Run(pipeline, requests), new CapturingLogger());

		Assert.AreEqual(1, createCount);
		List<string> expectedA = ["Alpha", "Gamma"];
		CollectionAssert.AreEqual(expectedA, projectA.ModuleNames);
		List<string> expectedB = ["Beta"];
		CollectionAssert.AreEqual(expectedB, projectB.ModuleNames);
	}

	/// <summary>
	/// Checks that the hook of a request gets the created target and only Alpha when Beta maps to another project file
	/// </summary>
	[TestMethod]
	public void TargetModelHookGetsTheCreatedTargetAndOnlyAlphaWhenOnlyAlphaMapsToTheProject()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"])], out _);
		UEBuildModuleCPP alpha = GetModule(target, "Alpha");
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new()
		{
			[alpha.RulesFile] = projectA,
			[GetModule(target, "Beta").RulesFile] = CreateProjectFile(testRootDirectory, "B"),
		};
		List<(UEBuildTarget Target, List<UEBuildModuleCPP> Modules)> hookCalls = [];
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (model, modules) => hookCalls.Add((model.Target, [.. modules.Select(x => x.Module)])))];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => target), requests);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		Assert.AreEqual(1, hookCalls.Count);
		Assert.AreSame(target, hookCalls[0].Target);
		List<UEBuildModuleCPP> expectedModules = [alpha];
		CollectionAssert.AreEqual(expectedModules, hookCalls[0].Modules);
	}

	/// <summary>
	/// Checks that a request without a module map calls its hook once with no modules, runs no global step, and returns no modules
	/// </summary>
	[TestMethod]
	public void RequestWithoutModuleMapCallsTheHookWithZeroModulesAndRunsTheGlobalStepZeroTimes()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		List<int> hookModuleCounts = [];
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), null, (model, modules) => hookModuleCounts.Add(modules.Count))];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => target), requests);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		List<int> expectedCounts = [0];
		CollectionAssert.AreEqual(expectedCounts, hookModuleCounts);
		Assert.AreEqual(0, _globalStepCount);
		Assert.AreSame(projectA, results[0].Value?.ProjectFile);
		Assert.AreEqual(0, results[0].Value?.Modules.Count);
	}

	/// <summary>
	/// Checks that a Create that throws for the second of two keys logs one warning with the target name and the exception, and that the first key still adds Alpha
	/// </summary>
	[TestMethod]
	public void MergeLogsOneWarningForTheSecondOfTwoKeysWhenItsCreateThrowsAndStillAddsAlphaOfTheFirst()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		TestProjectFile projectB = CreateProjectFile(testRootDirectory, "B");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new() { [GetModule(target, "Alpha").RulesFile] = projectA };
		InvalidOperationException createException = new("Create failed");
		TargetKey secondKey = TestStubTargets.CreateKey("Target1", [], []);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target0", [], []), moduleToProjectFile, (_, _) => { }),
			IntelliSenseMergeConsumer.CreateRequest(projectB, secondKey, moduleToProjectFile, (_, _) => { }),
		];
		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => key.TargetName == secondKey.TargetName ? throw createException : target), requests);
		CapturingLogger logger = new();

		IntelliSenseMergeConsumer.Merge(results, logger);

		Assert.AreEqual(1, logger.Entries.Count);
		Assert.AreEqual(LogLevel.Warning, logger.Entries[0].Level);
		Assert.AreEqual($"Exception while creating build target for {secondKey.TargetName}: {createException}", logger.Entries[0].Message);
		List<string> expectedA = ["Alpha"];
		CollectionAssert.AreEqual(expectedA, projectA.ModuleNames);
		Assert.AreEqual(0, projectB.ModuleNames.Count);
	}

	/// <summary>
	/// Checks that the merge rethrows the exception of the hook of the first of two requests on different keys, and adds no module to either project file
	/// </summary>
	[TestMethod]
	public void MergeRethrowsTheHookExceptionOfTheFirstOfTwoRequestsAndAddsNoModule()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget firstTarget = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target0"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		UEBuildTarget secondTarget = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target1"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		TestProjectFile projectB = CreateProjectFile(testRootDirectory, "B");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new()
		{
			[GetModule(firstTarget, "Alpha").RulesFile] = projectA,
			[GetModule(secondTarget, "Alpha").RulesFile] = projectB,
		};
		InvalidOperationException hookException = new("Hook failed");
		TargetKey firstKey = TestStubTargets.CreateKey("Target0", [], []);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			IntelliSenseMergeConsumer.CreateRequest(projectA, firstKey, moduleToProjectFile, (_, _) => throw hookException),
			IntelliSenseMergeConsumer.CreateRequest(projectB, TestStubTargets.CreateKey("Target1", [], []), moduleToProjectFile, (_, _) => { }),
		];
		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => key.TargetName == firstKey.TargetName ? firstTarget : secondTarget), requests);
		Assert.IsTrue(results[1].Succeeded, $"{results[1].ConsumerException}");

		InvalidOperationException exception = Assert.ThrowsExactly<InvalidOperationException>(() => IntelliSenseMergeConsumer.Merge(results, new CapturingLogger()));

		Assert.AreSame(hookException, exception);
		Assert.AreEqual(0, projectA.ModuleNames.Count);
		Assert.AreEqual(0, projectB.ModuleNames.Count);
	}

	/// <summary>
	/// Checks that the default TargetModel hook passes the created target and the Alpha module with its compile environment to the three-argument hook
	/// </summary>
	[TestMethod]
	public void DefaultTargetModelHookPassesTheTargetAndAlphaToTheThreeArgumentHook()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		UEBuildModuleCPP alpha = GetModule(target, "Alpha");
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new() { [alpha.RulesFile] = projectA };
		TestProjectFileGenerator generator = new();
		ILogger logger = new TestLogger();
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (model, modules) => generator.AddTarget(model, modules, logger))];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => target), requests);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		Assert.AreEqual(1, generator.Calls.Count);
		Assert.AreSame(target, generator.Calls[0].Target);
		Assert.AreEqual(1, generator.Calls[0].Modules.Count);
		Assert.AreSame(alpha, generator.Calls[0].Modules[0].Item1);
		Assert.AreSame(results[0].Value?.Modules[0].CompileEnvironment, generator.Calls[0].Modules[0].Item2);
	}

	/// <summary>
	/// Checks the arguments of the key of a Win64 project target of a target type, with the argument -Game
	/// </summary>
	/// <param name="targetType">The type of the target rules</param>
	/// <param name="expectedArguments">The arguments the key must hold, in order</param>
	private static void AssertKeyArguments(TargetType targetType, string[] expectedArguments)
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget target = CreateProjectTarget(testRootDirectory, targetType);

		TargetKey key = IntelliSenseMergeConsumer.CreateKey(target, UnrealTargetPlatform.Win64, ["-Game"], true, new ProjectGenerationContext(true, false));

		Assert.IsTrue(key.Arguments.SequenceEqual(expectedArguments), String.Join(" ", key.Arguments));
	}

	/// <summary>
	/// Creates a Win64 project target of a target type in a test directory
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="targetType">The type of the target rules</param>
	/// <returns>The project target</returns>
	private static ProjectTarget CreateProjectTarget(SafeTestDirectory testRootDirectory, TargetType targetType)
	{
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		TestStubTargets.CreateStubTarget(rootDirectory, [], out TargetRules targetRules);
		targetRules.Type = targetType;
		return new(FileReference.Combine(rootDirectory, "Source", "TestStubEditor.Target.cs"), FileReference.Combine(rootDirectory, "TestStubEditor.vcxproj"), targetRules.ProjectFile, targetRules, [UnrealTargetPlatform.Win64], (_, _) => targetRules, (_, _, _) => targetRules);
	}

	/// <summary>
	/// Creates a pipeline with the given Create and a global step that returns a stub environment and a test toolchain, and counts the global steps
	/// </summary>
	/// <param name="createTarget">Returns the target of a key</param>
	/// <returns>The pipeline</returns>
	private ProjectTargetPipeline CreatePipeline(Func<TargetKey, UEBuildTarget> createTarget)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (key, logger) => createTarget(key),
			CreateGlobalEnvironment = (target, builder, logger) =>
			{
				Interlocked.Increment(ref _globalStepCount);
				return new(TestStubTargets.CreateGlobalCompileEnvironment(), new TestToolChain(logger));
			},
		};
	}

	/// <summary>
	/// Runs requests with a new builder and no progress callback
	/// </summary>
	/// <param name="pipeline">The pipeline</param>
	/// <param name="requests">The requests</param>
	/// <returns>The results</returns>
	private static IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> Run(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<IntelliSenseTargetModules>> requests)
	{
		return pipeline.Run(requests, new NullActionGraphBuilder(new TestLogger()), null, new TestLogger());
	}

	/// <summary>
	/// Creates a test project file in a test directory
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="name">The name of the project file</param>
	/// <returns>The project file</returns>
	private static TestProjectFile CreateProjectFile(SafeTestDirectory testRootDirectory, string name)
	{
		return new(FileReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), $"{name}.test"));
	}

	/// <summary>
	/// Gets a module of the first binary of a target by name
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The module</returns>
	private static UEBuildModuleCPP GetModule(UEBuildTarget target, string moduleName)
	{
		return target.Binaries[0].Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == moduleName);
	}

	/// <summary>
	/// Project file that records the names of the modules added for IntelliSense
	/// </summary>
	/// <param name="projectFilePath">Path to the project file</param>
	private sealed class TestProjectFile(FileReference projectFilePath) : ProjectFile(projectFilePath, projectFilePath.Directory)
	{
		/// <summary>
		/// The names of the added modules, in call order
		/// </summary>
		public List<string> ModuleNames { get; } = [];

		/// <inheritdoc/>
		public override void AddModuleForIntelliSense(UEBuildModuleCPP module, CppCompileEnvironment compileEnvironment)
		{
			ModuleNames.Add(module.Name);
		}
	}

	/// <summary>
	/// Project file generator that writes nothing and records the calls of the three-argument IntelliSense hook
	/// </summary>
	private sealed class TestProjectFileGenerator() : ProjectFileGenerator(null, new CSharpProjectCache(NullLogger.Instance))
	{
		/// <summary>
		/// The target and the modules of each call of the three-argument hook, in call order
		/// </summary>
		public List<(UEBuildTarget Target, List<(UEBuildModuleCPP, CppCompileEnvironment)> Modules)> Calls { get; } = [];

		/// <inheritdoc/>
		public override string ProjectFileExtension => ".test";

		/// <inheritdoc/>
		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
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

		/// <inheritdoc/>
		protected override void AddTargetForIntellisense(UEBuildTarget target, IEnumerable<(UEBuildModuleCPP, CppCompileEnvironment)> modules, ILogger logger)
		{
			Calls.Add((target, [.. modules]));
		}

		/// <inheritdoc/>
		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir) => new TestProjectFile(initFilePath);

		/// <inheritdoc/>
		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger) => true;
	}

	/// <summary>
	/// Logger that records the level and the formatted message of each entry
	/// </summary>
	private sealed class CapturingLogger : ILogger
	{
		/// <summary>
		/// The level and the message of each entry, in log order
		/// </summary>
		public List<(LogLevel Level, string Message)> Entries { get; } = [];

		/// <inheritdoc/>
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

		/// <inheritdoc/>
		public bool IsEnabled(LogLevel logLevel) => true;

		/// <inheritdoc/>
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Entries.Add((logLevel, formatter(state, exception)));
	}
}
