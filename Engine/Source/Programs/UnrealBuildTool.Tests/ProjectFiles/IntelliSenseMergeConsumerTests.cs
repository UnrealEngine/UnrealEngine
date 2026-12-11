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
	/// Checks that the result of a request holds the toolchain defines that the model gives Alpha, and that the merge adds the toolchain definition TOOLCHAIN_ALPHA=1 and the undefinition TOOLCHAIN_BETA to the project file
	/// </summary>
	[TestMethod]
	public void RequestGivesTheModelToolchainDefinesOfAlphaToTheSlotAndMergeAddsToolchainAlphaEquals1AndUndefinitionToolchainBeta()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		DefaultProjectFile projectA = CreateDefaultProjectFile(testRootDirectory, "A");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new() { [GetModule(target, "Alpha").RulesFile] = projectA };
		List<ToolchainDefines> hookToolchainDefines = [];
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (model, modules) => hookToolchainDefines.Add(model.GetToolchainDefines(modules[0])))];
		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = Run(CreatePipeline(key => target, logger => new DefiningToolChain(logger)), requests);
		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");

		IntelliSenseMergeConsumer.Merge(results, new CapturingLogger());

		Assert.AreEqual(1, hookToolchainDefines.Count);
		Assert.AreSame(hookToolchainDefines[0], results[0].Value?.ToolchainDefines[0]);
		Assert.AreEqual(DefiningToolChain.Definition, projectA.IntelliSensePreprocessorDefinitions[^1]);
		List<string> expectedUndefinitions = [DefiningToolChain.Undefinition];
		CollectionAssert.AreEqual(expectedUndefinitions, projectA.IntelliSensePreprocessorUndefinitions);
	}

	/// <summary>
	/// Checks that a result with Gamma, Alpha and Beta adds the toolchain definitions of Alpha, Beta and Gamma after the module definitions of all three, each in intermediate directory order
	/// </summary>
	[TestMethod]
	public void MergeAppendsToolchainDefinitionsOfAlphaBetaGammaAfterEveryModuleDefinitionForModulesGammaAlphaBeta()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		string[] moduleNames = ["Gamma", "Alpha", "Beta"];
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, moduleNames)], out _);
		DefaultProjectFile projectA = CreateDefaultProjectFile(testRootDirectory, "A");
		List<TargetModuleEnvironment> modules = [.. moduleNames.Select(name => CreateModuleEnvironment(target, name, [GetModuleDefinition(name)]))];
		List<ToolchainDefines> toolchainDefines = [.. moduleNames.Select(name => new ToolchainDefines([GetToolchainDefinition(name)], []))];

		MergeOneResult(projectA, modules, toolchainDefines);

		string[] sortedNames = ["Alpha", "Beta", "Gamma"];
		List<string> expected = [.. sortedNames.Select(GetModuleDefinition), .. sortedNames.Select(GetToolchainDefinition)];
		CollectionAssert.AreEqual(expected, projectA.IntelliSensePreprocessorDefinitions);
	}

	/// <summary>
	/// Checks that the merge keeps the module definition SHARED=0 of Alpha and drops the toolchain definition SHARED=1 of Alpha
	/// </summary>
	[TestMethod]
	public void MergeKeepsModuleDefinitionSharedEquals0WhenTheToolchainOfAlphaDefinesSharedEquals1()
	{
		const string ModuleDefinition = "SHARED=0";
		const string ToolchainDefinition = "SHARED=1";
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		DefaultProjectFile projectA = CreateDefaultProjectFile(testRootDirectory, "A");

		MergeOneResult(projectA, [CreateModuleEnvironment(target, "Alpha", [ModuleDefinition])], [new ToolchainDefines([ToolchainDefinition], [])]);

		CollectionAssert.Contains(projectA.IntelliSensePreprocessorDefinitions, ModuleDefinition);
		CollectionAssert.DoesNotContain(projectA.IntelliSensePreprocessorDefinitions, ToolchainDefinition);
	}

	/// <summary>
	/// Checks that the merge adds the undefinition BETA once when the toolchain defines of Alpha and Gamma both undefine it
	/// </summary>
	[TestMethod]
	public void MergeAddsUndefinitionBetaOnceForAlphaAndGammaThatBothUndefineBeta()
	{
		const string Undefinition = "BETA";
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		string[] moduleNames = ["Alpha", "Gamma"];
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, moduleNames)], out _);
		DefaultProjectFile projectA = CreateDefaultProjectFile(testRootDirectory, "A");

		MergeOneResult(projectA, [.. moduleNames.Select(name => CreateModuleEnvironment(target, name, []))], [.. moduleNames.Select(_ => new ToolchainDefines([], [Undefinition]))]);

		List<string> expected = [Undefinition];
		CollectionAssert.AreEqual(expected, projectA.IntelliSensePreprocessorUndefinitions);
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
	/// Checks that a request and a combination request of one key for project file A create one target, that the combination reads Alpha once, and that the merge adds Alpha to A once
	/// </summary>
	[TestMethod]
	public void CombinationRequestOfTheRequestKeyReadsAlphaOnceAndMergeAddsAlphaToProjectAOnceWithOneCreate()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new()
		{
			[GetModule(target, "Alpha").RulesFile] = projectA,
		};
		int createCount = 0;
		ProjectTargetPipeline pipeline = CreatePipeline(key =>
		{
			Interlocked.Increment(ref createCount);
			return target;
		});
		TargetKey key = TestStubTargets.CreateKey("Target", [], []);
		List<string> readModuleNames = [];
		int readCount = 0;
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			IntelliSenseMergeConsumer.CreateRequest(projectA, key, moduleToProjectFile, (_, _) => { }),
			IntelliSenseMergeConsumer.CreateCombinationRequest(new IntelliSenseCombinationRequest(projectA, key, (model, modules) => readModuleNames.AddRange(modules.Select(x => x.Module.Name))), moduleToProjectFile, () => Interlocked.Increment(ref readCount)),
		];

		IntelliSenseMergeConsumer.Merge(Run(pipeline, requests), new CapturingLogger());

		Assert.AreEqual(1, createCount);
		Assert.AreEqual(1, readCount);
		List<string> expected = ["Alpha"];
		CollectionAssert.AreEqual(expected, readModuleNames);
		CollectionAssert.AreEqual(expected, projectA.ModuleNames);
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
	/// Checks that a request whose filter accepts Alpha and Beta gives project file A only Alpha after the closure restricts it to the rules file of Alpha
	/// </summary>
	[TestMethod]
	public void WithModuleClosureDropsModulesOutsideTheSet()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"])], out _);
		UEBuildModuleCPP alpha = GetModule(target, "Alpha");
		TestProjectFile projectA = CreateProjectFile(testRootDirectory, "A");
		Dictionary<FileReference, ProjectFile> moduleToProjectFile = new()
		{
			[alpha.RulesFile] = projectA,
			[GetModule(target, "Beta").RulesFile] = projectA,
		};
		HashSet<FileReference> closure = [alpha.RulesFile];
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [IntelliSenseMergeConsumer.WithModuleClosure(IntelliSenseMergeConsumer.CreateRequest(projectA, TestStubTargets.CreateKey("Target", [], []), moduleToProjectFile, (_, _) => { }), closure)];

		IntelliSenseMergeConsumer.Merge(Run(CreatePipeline(key => target), requests), new CapturingLogger());

		List<string> expected = [alpha.Name];
		CollectionAssert.AreEqual(expected, projectA.ModuleNames);
	}

	/// <summary>
	/// Checks that the closure returns a request without a module filter unchanged
	/// </summary>
	[TestMethod]
	public void WithModuleClosureKeepsRequestWithoutFilter()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTargetRequest<IntelliSenseTargetModules> request = IntelliSenseMergeConsumer.CreateRequest(CreateProjectFile(testRootDirectory, "A"), TestStubTargets.CreateKey("Target", [], []), null, (_, _) => { });
		HashSet<FileReference> closure = [];

		ProjectTargetRequest<IntelliSenseTargetModules> result = IntelliSenseMergeConsumer.WithModuleClosure(request, closure);

		Assert.AreSame(request, result);
	}

	/// <summary>
	/// Checks that the requests of an engine and a game target give the engine project only Alpha, which the game target holds, and the game project only Game, and that each result holds the request of the caller
	/// </summary>
	[TestMethod]
	public void RunRestrictsEngineModulesToGameTargetModules()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [stubs.CreateEngineRequest(), stubs.CreateGameRequest()];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = RunIntelliSenseRequests(CreatePipeline(stubs.Create), requests, requests.Length, stubs.GameProjectFile);
		IntelliSenseMergeConsumer.Merge(results, new CapturingLogger());

		List<string> expectedEngine = [stubs.Alpha.Name];
		CollectionAssert.AreEqual(expectedEngine, stubs.EngineProject.ModuleNames);
		List<string> expectedGame = [stubs.GameModule.Name];
		CollectionAssert.AreEqual(expectedGame, stubs.GameProject.ModuleNames);
		Assert.AreEqual(requests.Length, results.Count);
		Assert.AreSame(requests[0], results[0].Request);
		Assert.AreSame(requests[1], results[1].Request);
	}

	/// <summary>
	/// Checks that the requests of an engine and a game target give the engine project Alpha and Beta without a game project file
	/// </summary>
	[TestMethod]
	public void RunKeepsAllEngineModulesWithoutGameProject()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [stubs.CreateEngineRequest(), stubs.CreateGameRequest()];

		IntelliSenseMergeConsumer.Merge(RunIntelliSenseRequests(CreatePipeline(stubs.Create), requests, requests.Length, null), new CapturingLogger());

		List<string> expected = [stubs.Alpha.Name, stubs.Beta.Name];
		CollectionAssert.AreEqual(expected, stubs.EngineProject.ModuleNames);
	}

	/// <summary>
	/// Checks that the request of an engine target gives the engine project Alpha and Beta when no request has the game project file
	/// </summary>
	[TestMethod]
	public void RunKeepsAllEngineModulesWithoutGameRequest()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [stubs.CreateEngineRequest()];

		IntelliSenseMergeConsumer.Merge(RunIntelliSenseRequests(CreatePipeline(stubs.Create), requests, requests.Length, stubs.GameProjectFile), new CapturingLogger());

		List<string> expected = [stubs.Alpha.Name, stubs.Beta.Name];
		CollectionAssert.AreEqual(expected, stubs.EngineProject.ModuleNames);
	}

	/// <summary>
	/// Checks that the engine project gets Alpha and Beta when the Create of the game target throws
	/// </summary>
	[TestMethod]
	public void RunKeepsAllEngineModulesWhenGameCreateFails()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [stubs.CreateEngineRequest(), stubs.CreateGameRequest()];
		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = RunIntelliSenseRequests(CreatePipeline(key => key.TargetName == stubs.GameKey.TargetName ? throw new InvalidOperationException("Create failed") : stubs.Create(key)), requests, requests.Length, stubs.GameProjectFile);

		IntelliSenseMergeConsumer.Merge(results, new CapturingLogger());

		List<string> expected = [stubs.Alpha.Name, stubs.Beta.Name];
		CollectionAssert.AreEqual(expected, stubs.EngineProject.ModuleNames);
	}

	/// <summary>
	/// Checks that the engine project gets Alpha and Beta when the Create of the GameClient target throws and the Game target, which holds Alpha, succeeds
	/// </summary>
	[TestMethod]
	public void RunKeepsAllEngineModulesWhenOneGameTargetFails()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests = [stubs.CreateEngineRequest(), stubs.CreateGameRequest(), stubs.CreateGameClientRequest()];
		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = RunIntelliSenseRequests(CreatePipeline(key => key.TargetName == stubs.GameClientKey.TargetName ? throw new InvalidOperationException("Create failed") : stubs.Create(key)), requests, requests.Length, stubs.GameProjectFile);

		IntelliSenseMergeConsumer.Merge(results, new CapturingLogger());

		List<string> expected = [stubs.Alpha.Name, stubs.Beta.Name];
		CollectionAssert.AreEqual(expected, stubs.EngineProject.ModuleNames);
	}

	/// <summary>
	/// Checks that the result of the engine request holds Alpha and Beta when the hook of the game request, whose target holds Alpha, throws
	/// </summary>
	[TestMethod]
	public void RunKeepsAllEngineModulesWhenGameHookThrows()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			stubs.CreateEngineRequest(),
			IntelliSenseMergeConsumer.CreateRequest(stubs.GameProject, stubs.GameKey, stubs.ModuleToProjectFile, (_, _) => throw new InvalidOperationException("Hook failed")),
		];

		IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results = RunIntelliSenseRequests(CreatePipeline(stubs.Create), requests, requests.Length, stubs.GameProjectFile);

		Assert.IsFalse(results[1].Succeeded);
		List<string> expected = [stubs.Alpha.Name, stubs.Beta.Name];
		CollectionAssert.AreEqual(expected, results[0].Value?.Modules.Select(x => x.Module.Name).ToList());
	}

	/// <summary>
	/// Checks that the combination request of the engine key reads only Alpha and that the engine project gets only Alpha when only the GameClient target of a game combination request holds Beta
	/// </summary>
	[TestMethod]
	public void RunIgnoresGameCombinationTargetsForClosure()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		GameStubTargets stubs = new(testRootDirectory);
		List<string> engineReadModuleNames = [];
		ProjectTargetRequest<IntelliSenseTargetModules>[] requests =
		[
			stubs.CreateEngineRequest(),
			stubs.CreateGameRequest(),
			IntelliSenseMergeConsumer.CreateCombinationRequest(new IntelliSenseCombinationRequest(stubs.GameProject, stubs.GameClientKey, (_, _) => { }), stubs.ModuleToProjectFile, () => { }),
			IntelliSenseMergeConsumer.CreateCombinationRequest(new IntelliSenseCombinationRequest(stubs.EngineProject, stubs.EngineKey, (model, modules) => engineReadModuleNames.AddRange(modules.Select(x => x.Module.Name))), stubs.ModuleToProjectFile, () => { }),
		];

		IntelliSenseMergeConsumer.Merge(RunIntelliSenseRequests(CreatePipeline(stubs.Create), requests, 2, stubs.GameProjectFile), new CapturingLogger());

		List<string> expected = [stubs.Alpha.Name];
		CollectionAssert.AreEqual(expected, engineReadModuleNames);
		CollectionAssert.AreEqual(expected, stubs.EngineProject.ModuleNames);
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
	/// <param name="createToolChain">Creates the toolchain of the global step, or null for a toolchain without arguments</param>
	/// <returns>The pipeline</returns>
	private ProjectTargetPipeline CreatePipeline(Func<TargetKey, UEBuildTarget> createTarget, Func<ILogger, TestToolChain>? createToolChain = null)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (key, logger) => createTarget(key),
			CreateGlobalEnvironment = (target, builder, logger) =>
			{
				Interlocked.Increment(ref _globalStepCount);
				return new(TestStubTargets.CreateGlobalCompileEnvironment(), createToolChain?.Invoke(logger) ?? new TestToolChain(logger));
			},
		};
	}

	/// <summary>
	/// Merges one result of a request without a module map, with module environments and their toolchain defines
	/// </summary>
	/// <param name="projectFile">The project file of the result</param>
	/// <param name="modules">The module environments of the result</param>
	/// <param name="toolchainDefines">The toolchain defines of each module environment</param>
	private static void MergeOneResult(ProjectFile projectFile, IReadOnlyList<TargetModuleEnvironment> modules, IReadOnlyList<ToolchainDefines> toolchainDefines)
	{
		ProjectTargetRequest<IntelliSenseTargetModules> request = IntelliSenseMergeConsumer.CreateRequest(projectFile, TestStubTargets.CreateKey("Target", [], []), null, (_, _) => { });
		IntelliSenseMergeConsumer.Merge([new(request, new(projectFile, modules) { ToolchainDefines = toolchainDefines }, null, null)], new CapturingLogger());
	}

	/// <summary>
	/// Creates the environment of a module of the first binary of a target, with a stub compile environment that holds the given definitions
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="moduleName">The name of the module</param>
	/// <param name="definitions">The definitions of the compile environment</param>
	/// <returns>The module environment</returns>
	private static TargetModuleEnvironment CreateModuleEnvironment(UEBuildTarget target, string moduleName, string[] definitions)
	{
		CppCompileEnvironment compileEnvironment = TestStubTargets.CreateGlobalCompileEnvironment();
		compileEnvironment.Definitions.AddRange(definitions);
		return new(target.Binaries[0], GetModule(target, moduleName), compileEnvironment);
	}

	/// <summary>
	/// Gets the module definition of a module name
	/// </summary>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The definition</returns>
	private static string GetModuleDefinition(string moduleName) => $"{moduleName.ToUpperInvariant()}_MODULE=1";

	/// <summary>
	/// Gets the toolchain definition of a module name
	/// </summary>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The definition</returns>
	private static string GetToolchainDefinition(string moduleName) => $"{moduleName.ToUpperInvariant()}_TOOLCHAIN=1";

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
	/// Runs IntelliSense requests through the generator with a new builder
	/// </summary>
	/// <param name="pipeline">The pipeline</param>
	/// <param name="requests">The requests, base requests first</param>
	/// <param name="baseRequestCount">The number of base requests</param>
	/// <param name="gameProjectFile">The game project file, or null</param>
	/// <returns>The results</returns>
	private static IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> RunIntelliSenseRequests(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<IntelliSenseTargetModules>> requests, int baseRequestCount, FileReference? gameProjectFile)
	{
		return ProjectFileGenerator.RunIntelliSenseRequests(pipeline, requests, baseRequestCount, gameProjectFile, new NullActionGraphBuilder(new TestLogger()), new TestLogger());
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
	/// Creates a project file with the merged lists of the ProjectFile defaults in a test directory
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="name">The name of the project file</param>
	/// <returns>The project file</returns>
	private static DefaultProjectFile CreateDefaultProjectFile(SafeTestDirectory testRootDirectory, string name)
	{
		return new(FileReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), $"{name}.test"));
	}

	/// <summary>
	/// Gets a module of any binary of a target by name
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The module</returns>
	private static UEBuildModuleCPP GetModule(UEBuildTarget target, string moduleName)
	{
		return target.Binaries.SelectMany(x => x.Modules).OfType<UEBuildModuleCPP>().Single(x => x.Name == moduleName);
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
	/// Project file that overrides nothing, so its merged lists come from the ProjectFile defaults
	/// </summary>
	/// <param name="projectFilePath">Path to the project file</param>
	private sealed class DefaultProjectFile(FileReference projectFilePath) : ProjectFile(projectFilePath, projectFilePath.Directory)
	{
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
		public const string Definition = "TOOLCHAIN_ALPHA=1";

		/// <summary>
		/// The undefinition of the global arguments
		/// </summary>
		public const string Undefinition = "TOOLCHAIN_BETA";

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment)
		{
			return [$"/D{Definition}", $"/U{Undefinition}"];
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

	/// <summary>
	/// Stub targets of an engine project and a game project. The Engine target has the binaries [Alpha] and [Beta], the Game target has [Game] and the Alpha binary, and the GameClient target has [GameClient] and the Beta binary
	/// </summary>
	private sealed class GameStubTargets
	{
		/// <summary>
		/// The engine target, whose key has no project file
		/// </summary>
		private readonly UEBuildTarget _engine;

		/// <summary>
		/// The Game target of the game project
		/// </summary>
		private readonly UEBuildTarget _game;

		/// <summary>
		/// The GameClient target of the game project
		/// </summary>
		private readonly UEBuildTarget _gameClient;

		/// <summary>
		/// The Alpha module of the engine target
		/// </summary>
		public UEBuildModuleCPP Alpha { get; }

		/// <summary>
		/// The Beta module of the engine target
		/// </summary>
		public UEBuildModuleCPP Beta { get; }

		/// <summary>
		/// The Game module of the Game target
		/// </summary>
		public UEBuildModuleCPP GameModule { get; }

		/// <summary>
		/// The project file of the game targets
		/// </summary>
		public FileReference? GameProjectFile { get; }

		/// <summary>
		/// The project file that owns Alpha and Beta
		/// </summary>
		public TestProjectFile EngineProject { get; }

		/// <summary>
		/// The project file that owns Game and GameClient
		/// </summary>
		public TestProjectFile GameProject { get; }

		/// <summary>
		/// Maps the rules file of each module to the project file that owns it
		/// </summary>
		public Dictionary<FileReference, ProjectFile> ModuleToProjectFile { get; }

		/// <summary>
		/// The key of the engine target
		/// </summary>
		public TargetKey EngineKey { get; } = TestStubTargets.CreateKey("Engine", [], []);

		/// <summary>
		/// The key of the Game target
		/// </summary>
		public TargetKey GameKey { get; }

		/// <summary>
		/// The key of the GameClient target
		/// </summary>
		public TargetKey GameClientKey { get; }

		/// <summary>
		/// Creates the targets in a test directory: the engine target in its root, and each game target in its own subfolder
		/// </summary>
		/// <param name="testRootDirectory">The test directory</param>
		public GameStubTargets(SafeTestDirectory testRootDirectory)
		{
			DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
			_engine = TestStubTargets.CreateStubTarget(rootDirectory, [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Beta"])], out _);
			_game = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Game"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Game"])], out TargetRules gameRules);
			_game.Binaries.Add(_engine.Binaries[0]);
			_gameClient = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "GameClient"), [(UEBuildBinaryType.DynamicLinkLibrary, ["GameClient"])], out _);
			_gameClient.Binaries.Add(_engine.Binaries[1]);

			Alpha = GetModule(_engine, "Alpha");
			Beta = GetModule(_engine, "Beta");
			GameModule = GetModule(_game, "Game");
			GameProjectFile = gameRules.ProjectFile;
			EngineProject = CreateProjectFile(testRootDirectory, "Engine");
			GameProject = CreateProjectFile(testRootDirectory, "Game");
			ModuleToProjectFile = new()
			{
				[Alpha.RulesFile] = EngineProject,
				[Beta.RulesFile] = EngineProject,
				[GameModule.RulesFile] = GameProject,
				[GetModule(_gameClient, "GameClient").RulesFile] = GameProject,
			};
			GameKey = TestStubTargets.CreateKey("Game", [], []) with { ProjectFile = GameProjectFile };
			GameClientKey = TestStubTargets.CreateKey("GameClient", [], []) with { ProjectFile = GameProjectFile };
		}

		/// <summary>
		/// Returns the stub target of a key
		/// </summary>
		/// <param name="key">The key</param>
		/// <returns>The stub target of the target name of the key</returns>
		public UEBuildTarget Create(TargetKey key)
		{
			if (key.TargetName == GameKey.TargetName)
			{
				return _game;
			}
			return key.TargetName == GameClientKey.TargetName ? _gameClient : _engine;
		}

		/// <summary>
		/// Creates the request of the engine project for the engine key
		/// </summary>
		/// <returns>The request</returns>
		public ProjectTargetRequest<IntelliSenseTargetModules> CreateEngineRequest() => IntelliSenseMergeConsumer.CreateRequest(EngineProject, EngineKey, ModuleToProjectFile, (_, _) => { });

		/// <summary>
		/// Creates the request of the game project for the Game key
		/// </summary>
		/// <returns>The request</returns>
		public ProjectTargetRequest<IntelliSenseTargetModules> CreateGameRequest() => IntelliSenseMergeConsumer.CreateRequest(GameProject, GameKey, ModuleToProjectFile, (_, _) => { });

		/// <summary>
		/// Creates the request of the game project for the GameClient key
		/// </summary>
		/// <returns>The request</returns>
		public ProjectTargetRequest<IntelliSenseTargetModules> CreateGameClientRequest() => IntelliSenseMergeConsumer.CreateRequest(GameProject, GameClientKey, ModuleToProjectFile, (_, _) => { });
	}
}
