// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the keys, the module filter, the private include paths, the failure warnings, the toolchain information and the JSON files of the Rider requests
/// </summary>
[TestClass]
public class RiderProjectFileTests
{
	private const string Alpha = "Alpha";
	private const string Beta = "Beta";
	private const string Gamma = "Gamma";

	/// <summary>
	/// Checks that the key of the arguments -Game -Foo -Minimize, with -Game and -Minimize used, holds the three arguments in order and the used indices 0 and 2
	/// </summary>
	[TestMethod]
	public void CreateKeyGivesUsedIndices0And2ForArgumentsMinusGameMinusFooMinusMinimizeWithMinusGameAndMinusMinimizeUsed()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget projectTarget = CreateProjectTarget(testRootDirectory, TargetType.Game);
		List<string> rawArguments = ["-Game", "-Foo", "-Minimize"];
		CommandLineArguments arguments = new([.. rawArguments]);
		Assert.IsTrue(arguments.HasOption(rawArguments[0]));
		Assert.IsTrue(arguments.HasOption(rawArguments[2]));

		TargetKey key = RiderProjectFile.CreateKey(projectTarget, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, arguments, new ProjectGenerationContext(true, false));

		List<string> actualArguments = [.. key.Arguments];
		CollectionAssert.AreEqual(rawArguments, actualArguments);
		List<int> expectedIndices = [0, 2];
		List<int> actualIndices = [.. key.UsedArgumentIndices];
		CollectionAssert.AreEqual(expectedIndices, actualIndices);
	}

	/// <summary>
	/// Checks that the descriptor of the key of -Game -Foo=1, with -Game used, has only -Foo=1 as additional argument, as a descriptor made from the shared arguments has
	/// </summary>
	[TestMethod]
	public void CreateKeyDescriptorPassesOnlyMinusFooEquals1AsAdditionalArgumentLikeADescriptorOfTheSharedArguments()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget projectTarget = CreateProjectTarget(testRootDirectory, TargetType.Game);
		const string GameArgument = "-Game";
		const string FooArgument = "-Foo=1";
		CommandLineArguments arguments = new([GameArgument, FooArgument]);
		Assert.IsTrue(arguments.HasOption(GameArgument));

		TargetKey key = RiderProjectFile.CreateKey(projectTarget, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, arguments, new ProjectGenerationContext(true, false));
		TargetDescriptor sharedDescriptor = new(projectTarget.UnrealProjectFilePath, projectTarget.Name, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, key.Architectures, arguments);

		List<string> keyAdditionalArguments = [.. key.CreateDescriptor().AdditionalArguments.GetRawArray()];
		List<string> sharedAdditionalArguments = [.. sharedDescriptor.AdditionalArguments.GetRawArray()];
		CollectionAssert.AreEqual(sharedAdditionalArguments, keyAdditionalArguments);
		List<string> expected = [FooArgument];
		CollectionAssert.AreEqual(expected, keyAdditionalArguments);
	}

	/// <summary>
	/// Checks that the key of a Win64 Development target holds its project and name, the active Win64 architectures, no descriptor environment, the GenerateProjectFiles rules environment, no skipped rules compile, no precompiled modules and the generation context
	/// </summary>
	[TestMethod]
	public void CreateKeyGivesTheProjectTargetWin64DevelopmentAndGenerateProjectFilesRulesEnvironmentWithoutSkipRulesCompileOrPrecompiled()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget projectTarget = CreateProjectTarget(testRootDirectory, TargetType.Game);
		ProjectGenerationContext generationContext = new(true, false);

		TargetKey key = RiderProjectFile.CreateKey(projectTarget, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, new CommandLineArguments([]), generationContext);

		Assert.IsNotNull(key.ProjectFile);
		Assert.AreEqual(projectTarget.UnrealProjectFilePath, key.ProjectFile);
		Assert.AreEqual(projectTarget.Name, key.TargetName);
		Assert.AreEqual(UnrealTargetPlatform.Win64, key.Platform);
		Assert.AreEqual(UnrealTargetConfiguration.Development, key.Configuration);
		Assert.AreEqual(UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Win64).ArchitectureConfig.ActiveArchitectures(projectTarget.UnrealProjectFilePath, projectTarget.Name).ToString(), key.Architectures.ToString());
		Assert.IsNull(key.DescriptorIntermediateEnvironment);
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.RulesIntermediateEnvironment);
		Assert.IsFalse(key.SkipRulesCompile);
		Assert.IsFalse(key.UsePrecompiled);
		Assert.AreSame(generationContext, key.GenerationContext);
	}

	/// <summary>
	/// Checks that the filter of the binaries Alpha, Beta and Beta, Gamma accepts Alpha and Beta of the first binary and Gamma of the second, and rejects Beta of the second
	/// </summary>
	[TestMethod]
	public void CreateModuleFilterAcceptsBetaInBinaryAlphaBetaAndRejectsItInBinaryBetaGamma()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, [Alpha, Beta]), (UEBuildBinaryType.DynamicLinkLibrary, [Beta, Gamma])], out _);
		UEBuildBinary first = target.Binaries[0];
		UEBuildBinary second = target.Binaries[1];

		Func<UEBuildBinary, UEBuildModuleCPP, bool> filter = RiderProjectFile.CreateModuleFilter(target.Binaries);

		Assert.IsTrue(filter(first, GetModule(first, Alpha)));
		Assert.IsTrue(filter(first, GetModule(first, Beta)));
		Assert.IsFalse(filter(second, GetModule(second, Beta)));
		Assert.IsTrue(filter(second, GetModule(second, Gamma)));
	}

	/// <summary>
	/// Checks that the private include paths list the paths of the module in their order, then the one user include path of an environment, and that the set of the module is unchanged
	/// </summary>
	[TestMethod]
	public void GetPrivateIncludePathsReturnsTheModulePathsThenOneUserIncludePathAndLeavesTheModuleUnchanged()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(rootDirectory, [(UEBuildBinaryType.DynamicLinkLibrary, [Alpha])], out _);
		UEBuildModuleCPP alpha = GetModule(target.Binaries[0], Alpha);
		alpha.PrivateIncludePaths.Add(DirectoryReference.Combine(rootDirectory, "PrivateB"));
		alpha.PrivateIncludePaths.Add(DirectoryReference.Combine(rootDirectory, "PrivateA"));
		List<DirectoryReference> modulePaths = [.. alpha.PrivateIncludePaths];
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
		DirectoryReference userIncludePath = DirectoryReference.Combine(rootDirectory, "User");
		environment.UserIncludePaths.Add(userIncludePath);

		HashSet<DirectoryReference> privateIncludePaths = RiderProjectFile.GetPrivateIncludePaths(alpha, environment);

		List<DirectoryReference> expected = [.. modulePaths, userIncludePath];
		List<DirectoryReference> actual = [.. privateIncludePaths];
		CollectionAssert.AreEqual(expected, actual);
		List<DirectoryReference> actualModulePaths = [.. alpha.PrivateIncludePaths];
		CollectionAssert.AreEqual(modulePaths, actualModulePaths);
	}

	/// <summary>
	/// Checks that a Create failure, a success and a consumer failure give four warnings in slot order: the target, platform and configuration, then the exception, of each failure
	/// </summary>
	[TestMethod]
	public void LogFailuresLogsTargetPlatformAndConfigurationThenTheExceptionForOneCreateAndOneConsumerFailureAndNothingForOneSuccess()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		InvalidOperationException createException = new("Create failed");
		InvalidOperationException consumerException = new("Consumer failed");
		TargetKey createKey = TestStubTargets.CreateKey("Target0", [], []);
		TargetKey consumerKey = TestStubTargets.CreateKey("Target2", [], []);
		FileReference outputFile = FileReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), "Target1.json");
		ProjectTargetResult<FileReference>[] results =
		[
			new(CreateRequest(createKey, outputFile), null, createException, null),
			new(CreateRequest(TestStubTargets.CreateKey("Target1", [], []), outputFile), outputFile, null, null),
			new(CreateRequest(consumerKey, outputFile), null, null, consumerException),
		];
		CapturingLogger logger = new();

		RiderProjectFile.LogFailures(results, logger);

		List<(LogLevel, string)> expected =
		[
			(LogLevel.Warning, GetIncludeDataWarning(createKey)),
			(LogLevel.Warning, createException.ToString()),
			(LogLevel.Warning, GetIncludeDataWarning(consumerKey)),
			(LogLevel.Warning, consumerException.ToString()),
		];
		CollectionAssert.AreEqual(expected, logger.Entries);
	}

	/// <summary>
	/// Checks that the JSON file of a request for a Game target with the binaries Alpha, Beta and Beta, Gamma has two binaries and the modules Alpha, Beta and Gamma once each, in that order
	/// </summary>
	[TestMethod]
	public void CreateRequestsWritesModulesAlphaBetaGammaOnceForBinariesAlphaBetaAndBetaGamma()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		(UEBuildBinaryType, string[])[] binaries = [(UEBuildBinaryType.DynamicLinkLibrary, [Alpha, Beta]), (UEBuildBinaryType.DynamicLinkLibrary, [Beta, Gamma])];
		UEBuildTarget target = TestStubTargets.CreateStubTarget(rootDirectory, binaries, out TargetRules targetRules);

		JsonElement json = WriteRequest(rootDirectory, target, targetRules, new TestToolChain(new TestLogger()));

		Assert.AreEqual(binaries.Length, json.GetProperty("Binaries").GetArrayLength());
		List<string> expectedModules = [Alpha, Beta, Gamma];
		List<string> actualModules = [.. json.GetProperty("Modules").EnumerateObject().Select(x => x.Name)];
		CollectionAssert.AreEqual(expectedModules, actualModules);
	}

	/// <summary>
	/// Checks that the root toolchain information holds the definition of the toolchain with the value 0, that Gamma, the only module with exceptions, holds it with the value 1, and that Alpha holds no definitions
	/// </summary>
	[TestMethod]
	public void CreateRequestsWritesRootDefinitionZeroAndGammaDefinitionOneWhenOnlyGammaEnablesExceptions()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(rootDirectory, [(UEBuildBinaryType.DynamicLinkLibrary, [Alpha, Beta]), (UEBuildBinaryType.DynamicLinkLibrary, [Beta, Gamma])], out TargetRules targetRules);
		GetModule(target.Binaries[1], Gamma).Rules.bEnableExceptions = true;

		JsonElement json = WriteRequest(rootDirectory, target, targetRules, new ExceptionDefinitionToolChain(new TestLogger()));

		List<string> expectedRootDefinitions = [$"{ExceptionDefinitionToolChain.DefinitionName}=0"];
		CollectionAssert.AreEqual(expectedRootDefinitions, GetStrings(json.GetProperty("ToolchainInfo"), "Definitions"));
		JsonElement modules = json.GetProperty("Modules");
		List<string> expectedGammaDefinitions = [$"{ExceptionDefinitionToolChain.DefinitionName}=1"];
		CollectionAssert.AreEqual(expectedGammaDefinitions, GetStrings(modules.GetProperty(Gamma).GetProperty("ToolchainInfo"), "Definitions"));
		Assert.IsFalse(modules.GetProperty(Alpha).TryGetProperty("ToolchainInfo", out JsonElement alphaToolchainInfo) && alphaToolchainInfo.TryGetProperty("Definitions", out _));
	}

	/// <summary>
	/// Checks that the toolchain information of an environment with the architectures arm64 and x64 names arm64 and the arm64 precompiled header
	/// </summary>
	[TestMethod]
	public void GenerateToolchainInfoGivesTheArm64ArchitectureAndPrecompiledHeaderForArm64AndX64()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(rootDirectory, [], out _);
		CppCompileEnvironment environment = new(UnrealTargetPlatform.Mac, CppConfiguration.Development, new UnrealArchitectures([UnrealArch.Arm64, UnrealArch.X64]), SourceFileMetadataCache.CreateHierarchy(null, new TestLogger()));
		CPPOutput output = new();
		output.PerArchPrecompiledHeaderFiles[UnrealArch.Arm64] = FileItem.GetItemByFileReference(FileReference.Combine(rootDirectory, "SharedPCH.arm64.h.gch"));
		output.PerArchPrecompiledHeaderFiles[UnrealArch.X64] = FileItem.GetItemByFileReference(FileReference.Combine(rootDirectory, "SharedPCH.x64.h.gch"));
		FileItem headerFile = FileItem.GetItemByFileReference(FileReference.Combine(rootDirectory, "SharedPCH.h"));
		environment.PCHInstance = new(headerFile, headerFile, environment, output, new HashSet<string>());

		ToolchainInfo toolchainInfo = RiderProjectFile.GenerateToolchainInfo(target, environment, new([], []));

		Assert.AreEqual(UnrealArch.Arm64.ToString(), toolchainInfo.Architecture);
		Assert.AreEqual(output.PerArchPrecompiledHeaderFiles[UnrealArch.Arm64].ToString(), toolchainInfo.PrecompiledHeaderFile);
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
	/// Creates the requests of a stub project for the host platform and Development, runs them on a stub target and parses the one JSON file
	/// </summary>
	/// <param name="rootDirectory">The test directory, which receives the JSON file</param>
	/// <param name="target">The stub target that the pipeline creates</param>
	/// <param name="targetRules">The rules of the stub target</param>
	/// <param name="toolChain">The toolchain of the global step</param>
	/// <returns>The parsed JSON file</returns>
	private static JsonElement WriteRequest(DirectoryReference rootDirectory, UEBuildTarget target, TargetRules targetRules, UEToolChain toolChain)
	{
		UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
		DirectoryReference riderDirectory = DirectoryReference.Combine(rootDirectory, "Rider");
		RiderProjectFile projectFile = new(FileReference.Combine(riderDirectory, "TestStub.json"), rootDirectory, riderDirectory, [], new CommandLineArguments([]), new ProjectGenerationContext(true, false)) { IsStubProject = true };
		projectFile.ProjectTargets.Add(CreateProjectTarget(rootDirectory, targetRules, TargetType.Game));

		IReadOnlyList<ProjectTargetRequest<FileReference>> requests = projectFile.CreateRequests([hostPlatform], [UnrealTargetConfiguration.Development], new PlatformProjectGeneratorCollection(), JsonWriterStyle.Readable, () => { }, new TestLogger());
		Assert.AreEqual(1, requests.Count);
		IReadOnlyList<ProjectTargetResult<FileReference>> results = CreatePipeline(target, toolChain).Run(requests, new NullActionGraphBuilder(new TestLogger()), null, new TestLogger());

		Assert.AreEqual(1, results.Count);
		Assert.IsTrue(results[0].Succeeded, $"{results[0].CreateException}{results[0].ConsumerException}");
		FileReference outputFile = results[0].Value ?? throw new AssertFailedException("The request returned no file");
		using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllText(outputFile));
		return document.RootElement.Clone();
	}

	/// <summary>
	/// Creates a project target of the host platform from the rules of a stub target without binaries
	/// </summary>
	/// <param name="testRootDirectory">The test directory</param>
	/// <param name="targetType">The type of the target rules</param>
	/// <returns>The project target</returns>
	private static ProjectTarget CreateProjectTarget(SafeTestDirectory testRootDirectory, TargetType targetType)
	{
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		TestStubTargets.CreateStubTarget(rootDirectory, [], out TargetRules targetRules);
		return CreateProjectTarget(rootDirectory, targetRules, targetType);
	}

	/// <summary>
	/// Creates a project target of the host platform from the rules of a stub target
	/// </summary>
	/// <param name="rootDirectory">The directory of the stub target</param>
	/// <param name="targetRules">The rules of the stub target, whose type is set</param>
	/// <param name="targetType">The type of the target rules</param>
	/// <returns>The project target</returns>
	private static ProjectTarget CreateProjectTarget(DirectoryReference rootDirectory, TargetRules targetRules, TargetType targetType)
	{
		targetRules.Type = targetType;
		return new(FileReference.Combine(rootDirectory, "Source", "TestStubEditor.Target.cs"), FileReference.Combine(rootDirectory, "TestStubEditor.vcxproj"), targetRules.ProjectFile, targetRules, [BuildHostPlatform.Current.Platform], (_, _) => targetRules, (_, _, _) => targetRules);
	}

	/// <summary>
	/// Creates a pipeline whose Create returns a stub target and whose global step returns a stub environment and a toolchain
	/// </summary>
	/// <param name="target">The target of every key</param>
	/// <param name="toolChain">The toolchain of the global step</param>
	/// <returns>The pipeline</returns>
	private static ProjectTargetPipeline CreatePipeline(UEBuildTarget target, UEToolChain toolChain)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (_, _) => target,
			CreateGlobalEnvironment = (_, _, _) => new(TestStubTargets.CreateGlobalCompileEnvironment(), toolChain),
		};
	}

	/// <summary>
	/// Creates a request that needs no module environments and returns a file
	/// </summary>
	/// <param name="key">The key of the request</param>
	/// <param name="outputFile">The file that the consumer returns</param>
	/// <returns>The request</returns>
	private static ProjectTargetRequest<FileReference> CreateRequest(TargetKey key, FileReference outputFile)
	{
		return new(key, null, (_, _) => outputFile);
	}

	/// <summary>
	/// Gets the warning that names the target, platform and configuration of a failed key
	/// </summary>
	/// <param name="key">The key</param>
	/// <returns>The formatted warning</returns>
	private static string GetIncludeDataWarning(TargetKey key)
	{
		return $"Exception while generating include data for Target:{key.TargetName}, Platform: {key.Platform}, Configuration: {key.Configuration}";
	}

	/// <summary>
	/// Gets a module of a binary by name
	/// </summary>
	/// <param name="binary">The binary</param>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The module</returns>
	private static UEBuildModuleCPP GetModule(UEBuildBinary binary, string moduleName)
	{
		return binary.Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == moduleName);
	}

	/// <summary>
	/// Gets the strings of an array field, and fails when the field is missing
	/// </summary>
	/// <param name="json">The object</param>
	/// <param name="key">The key of the field</param>
	/// <returns>The strings in order</returns>
	private static List<string?> GetStrings(JsonElement json, string key)
	{
		Assert.IsTrue(json.TryGetProperty(key, out JsonElement array), $"No {key} in {json}");
		return [.. array.EnumerateArray().Select(x => x.GetString())];
	}

	/// <summary>
	/// Toolchain whose C++ arguments define <see cref="DefinitionName"/> as 1 when the environment enables exceptions, else as 0
	/// </summary>
	/// <param name="logger">Logger for output</param>
	private sealed class ExceptionDefinitionToolChain(ILogger logger) : TestToolChain(logger)
	{
		/// <summary>
		/// The name of the definition
		/// </summary>
		public const string DefinitionName = "TEST_ENABLE_EXCEPTIONS";

		/// <inheritdoc/>
		public override IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment compileEnvironment) => [$"/D{DefinitionName}={(compileEnvironment.EnableExceptions ? 1 : 0)}"];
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
