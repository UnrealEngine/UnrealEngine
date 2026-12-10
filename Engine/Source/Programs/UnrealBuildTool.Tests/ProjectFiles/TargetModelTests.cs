// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the target key and for the lazy facts of the target model
/// </summary>
[TestClass]
public class TargetModelTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(30);

	private int _globalStepCount;
	private int _toolchainArgumentCalls;

	/// <summary>
	/// Checks that two consumers of one key read the same global environment and toolchain, and their module environments, from one global step
	/// </summary>
	[TestMethod]
	public void TwoConsumersReadGlobalEnvironmentToolChainAndTwoModuleEnvironmentsFromOneGlobalStep()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"])], out _);
		ProjectTargetPipeline pipeline = CreatePipeline(target, null);
		TargetKey key = TestStubTargets.CreateKey("Target", [], []);
		ProjectTargetRequest<(CppCompileEnvironment GlobalEnvironment, UEToolChain ToolChain, int ModuleCount)>[] requests =
		[
			new(key, model => (binary, module) => true, (model, modules) => (model.GlobalEnvironment, model.ToolChain, modules.Count)),
			new(key, model => (binary, module) => true, (model, modules) => (model.GlobalEnvironment, model.ToolChain, modules.Count)),
		];

		IReadOnlyList<ProjectTargetResult<(CppCompileEnvironment GlobalEnvironment, UEToolChain ToolChain, int ModuleCount)>> results = Run(pipeline, requests);

		Assert.IsTrue(results.All(x => x.Succeeded), $"{results.Select(x => x.ConsumerException).FirstOrDefault(x => x != null)}");
		Assert.AreEqual(1, _globalStepCount);
		Assert.AreSame(results[0].Value.GlobalEnvironment, results[1].Value.GlobalEnvironment);
		Assert.AreSame(results[0].Value.ToolChain, results[1].Value.ToolChain);
		Assert.AreEqual(2, results[0].Value.ModuleCount);
		Assert.AreEqual(2, results[1].Value.ModuleCount);
	}

	/// <summary>
	/// Checks that eight parallel calls and a later call of GetToolchainDefines return one instance, computed once
	/// </summary>
	[TestMethod]
	public void GetToolchainDefinesReturnsOneInstanceFromEightParallelCallsAndASecondCall()
	{
		const int ParallelCalls = 8;
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		ProjectTargetPipeline pipeline = CreatePipeline(target, null);
		ProjectTargetRequest<List<ToolchainDefines>> request = new(TestStubTargets.CreateKey("Target", [], []), model => (binary, module) => true, (model, modules) =>
		{
			using CountdownEvent ready = new(ParallelCalls);
			using ManualResetEventSlim start = new();
			Task<ToolchainDefines>[] tasks = [.. Enumerable.Range(0, ParallelCalls).Select(index => Task.Factory.StartNew(() =>
			{
				ready.Signal();
				start.Wait(s_timeout);
				return model.GetToolchainDefines(modules[0]);
			}, CancellationToken.None, TaskCreationOptions.LongRunning, TaskScheduler.Default))];
			Assert.IsTrue(ready.Wait(s_timeout));
			start.Set();
			Assert.IsTrue(Task.WaitAll(tasks, s_timeout));
			return [.. tasks.Select(x => x.Result), model.GetToolchainDefines(modules[0])];
		});

		IReadOnlyList<ProjectTargetResult<List<ToolchainDefines>>> results = Run(pipeline, [request]);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		List<ToolchainDefines> defines = results[0].Value ?? [];
		Assert.AreEqual(ParallelCalls + 1, defines.Count);
		foreach (ToolchainDefines define in defines)
		{
			Assert.AreSame(defines[0], define);
		}
		Assert.AreEqual(1, _toolchainArgumentCalls);
		List<string> expectedDefinitions = [CountingToolChain.Definition];
		List<string> actualDefinitions = [.. defines[0].Definitions];
		CollectionAssert.AreEqual(expectedDefinitions, actualDefinitions);
	}

	/// <summary>
	/// Checks that GetToolchainDefines rejects a value-equal copy of a module environment that the model created
	/// </summary>
	[TestMethod]
	public void GetToolchainDefinesThrowsArgumentExceptionForValueEqualCopyOfModuleEnvironment()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		ProjectTargetPipeline pipeline = CreatePipeline(target, null);
		ProjectTargetRequest<bool> request = new(TestStubTargets.CreateKey("Target", [], []), model => (binary, module) => true, (model, modules) =>
		{
			TargetModuleEnvironment copy = new(modules[0].Binary, modules[0].Module, modules[0].CompileEnvironment);
			Assert.AreEqual(modules[0], copy);
			Assert.ThrowsExactly<ArgumentException>(() => model.GetToolchainDefines(copy));
			return true;
		});

		IReadOnlyList<ProjectTargetResult<bool>> results = Run(pipeline, [request]);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
	}

	/// <summary>
	/// Checks that a key whose requests have no module filter and read no fact never runs the global step
	/// </summary>
	[TestMethod]
	public void KeyWithoutModuleFilterThatReadsNoFactRunsGlobalStepZeroTimes()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		ProjectTargetPipeline pipeline = CreatePipeline(target, null);
		TargetKey key = TestStubTargets.CreateKey("Target", [], []);
		ProjectTargetRequest<int>[] requests =
		[
			new(key, null, (model, modules) => modules.Count),
			new(key, null, (model, modules) => model.Binaries.Count),
		];

		IReadOnlyList<ProjectTargetResult<int>> results = Run(pipeline, requests);

		Assert.IsTrue(results.All(x => x.Succeeded));
		Assert.AreEqual(0, results[0].Value);
		Assert.AreEqual(1, results[1].Value);
		Assert.AreEqual(0, _globalStepCount);
	}

	/// <summary>
	/// Checks that a cached global environment skips the global step until the toolchain is read, which runs it once and keeps the cached environment
	/// </summary>
	[TestMethod]
	public void CachedGlobalEnvironmentRunsGlobalStepZeroTimesUntilToolChainIsReadAndThenOnce()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [], out _);
		CppCompileEnvironment cachedEnvironment = TestStubTargets.CreateGlobalCompileEnvironment();
		ProjectTargetPipeline pipeline = CreatePipeline(target, key => cachedEnvironment);
		ProjectTargetRequest<(CppCompileEnvironment First, int CountBeforeToolChain, int CountAfterToolChain, CppCompileEnvironment Last)> request = new(TestStubTargets.CreateKey("Target", [], []), null, (model, modules) =>
		{
			CppCompileEnvironment first = model.GlobalEnvironment;
			int countBeforeToolChain = _globalStepCount;
			_ = model.ToolChain;
			return (first, countBeforeToolChain, _globalStepCount, model.GlobalEnvironment);
		});

		IReadOnlyList<ProjectTargetResult<(CppCompileEnvironment First, int CountBeforeToolChain, int CountAfterToolChain, CppCompileEnvironment Last)>> results = Run(pipeline, [request]);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].ConsumerException}");
		Assert.AreSame(cachedEnvironment, results[0].Value.First);
		Assert.AreEqual(0, results[0].Value.CountBeforeToolChain);
		Assert.AreEqual(1, results[0].Value.CountAfterToolChain);
		Assert.AreSame(cachedEnvironment, results[0].Value.Last);
	}

	/// <summary>
	/// Checks that a key without a descriptor intermediate environment gives the IWYU environment that a new descriptor computes from -IWYU
	/// </summary>
	[TestMethod]
	public void CreateDescriptorWithoutDescriptorIntermediateEnvironmentGivesIWYUOfNewDescriptorWithSameArguments()
	{
		TargetKey key = TestStubTargets.CreateKey("Target", ["-IWYU"], []) with { DescriptorIntermediateEnvironment = null };
		TargetDescriptor expected = new(key.ProjectFile, key.TargetName, key.Platform, key.Configuration, key.Architectures, new CommandLineArguments(["-IWYU"]));

		TargetDescriptor descriptor = key.CreateDescriptor();

		Assert.AreEqual(UnrealIntermediateEnvironment.IWYU, expected.IntermediateEnvironment);
		Assert.AreEqual(expected.IntermediateEnvironment, descriptor.IntermediateEnvironment);
	}

	/// <summary>
	/// Checks that a key with the GenerateProjectFiles descriptor intermediate environment and a generation context sets both on the descriptor
	/// </summary>
	[TestMethod]
	public void CreateDescriptorWithGenerateProjectFilesGivesGenerateProjectFilesAndTheGenerationContext()
	{
		ProjectGenerationContext generationContext = new(true, false);
		TargetKey key = TestStubTargets.CreateKey("Target", ["-IWYU"], []) with { GenerationContext = generationContext };

		TargetDescriptor descriptor = key.CreateDescriptor();

		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.DescriptorIntermediateEnvironment);
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, descriptor.IntermediateEnvironment);
		Assert.AreSame(generationContext, descriptor.GenerationContext);
	}

	/// <summary>
	/// Checks that a key with the arguments -Alpha and -Beta and the used index 0 gives -Beta as the only additional argument
	/// </summary>
	[TestMethod]
	public void CreateDescriptorWithAlphaBetaAndUsedIndex0KeepsOnlyBetaAsAdditionalArgument()
	{
		TargetKey key = TestStubTargets.CreateKey("Target", ["-Alpha", "-Beta"], [0]);

		TargetDescriptor descriptor = key.CreateDescriptor();

		List<string> expected = ["-Beta"];
		CollectionAssert.AreEqual(expected, descriptor.AdditionalArguments.GetRawArray());
	}

	/// <summary>
	/// Checks that keys with equal values in new lists and architectures are equal with equal hash codes, and that a target name in another case is a different key
	/// </summary>
	[TestMethod]
	public void KeyEqualsKeyWithEqualValuesInNewListsButNotKeyWithLowerCaseTargetName()
	{
		TargetKey key = TestStubTargets.CreateKey("Target", ["-Alpha"], [0]);
		TargetKey equalKey = TestStubTargets.CreateKey("Target", ["-Alpha"], [0]);
		TargetKey lowerCaseKey = TestStubTargets.CreateKey("target", ["-Alpha"], [0]);

		Assert.AreEqual(key, equalKey);
		Assert.AreEqual(key.GetHashCode(), equalKey.GetHashCode());
		Assert.AreNotEqual(key, lowerCaseKey);
	}

	/// <summary>
	/// Creates a pipeline that returns a target for every key, with a global step that returns a stub environment and a counting toolchain, and counts its calls
	/// </summary>
	/// <param name="target">The target of every key</param>
	/// <param name="findCachedGlobalEnvironment">Returns the cached global environment of a key, or null</param>
	/// <returns>The pipeline</returns>
	private ProjectTargetPipeline CreatePipeline(UEBuildTarget target, Func<TargetKey, CppCompileEnvironment?>? findCachedGlobalEnvironment)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (key, logger) => target,
			CreateGlobalEnvironment = (target, builder, logger) =>
			{
				Interlocked.Increment(ref _globalStepCount);
				return new(TestStubTargets.CreateGlobalCompileEnvironment(), new CountingToolChain(() => Interlocked.Increment(ref _toolchainArgumentCalls), logger));
			},
			FindCachedGlobalEnvironment = findCachedGlobalEnvironment,
		};
	}

	/// <summary>
	/// Runs requests with a new builder and no progress callback
	/// </summary>
	/// <typeparam name="TResult">The type of the consumer values</typeparam>
	/// <param name="pipeline">The pipeline</param>
	/// <param name="requests">The requests</param>
	/// <returns>The results</returns>
	private static IReadOnlyList<ProjectTargetResult<TResult>> Run<TResult>(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<TResult>> requests)
	{
		return pipeline.Run(requests, new NullActionGraphBuilder(new TestLogger()), null, new TestLogger());
	}

	/// <summary>
	/// Toolchain whose global arguments hold one definition and report each call
	/// </summary>
	private sealed class CountingToolChain : TestToolChain
	{
		/// <summary>
		/// The definition of the global arguments
		/// </summary>
		public const string Definition = "COUNTED=1";

		private readonly System.Action _onGlobalArguments;

		/// <summary>
		/// Creates the toolchain
		/// </summary>
		/// <param name="onGlobalArguments">Called for each call of GetGlobalCommandLineArgs</param>
		/// <param name="logger">Logger for output</param>
		public CountingToolChain(System.Action onGlobalArguments, ILogger logger) : base(logger)
		{
			_onGlobalArguments = onGlobalArguments;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment)
		{
			_onGlobalArguments();
			return [$"/D{Definition}"];
		}
	}
}
