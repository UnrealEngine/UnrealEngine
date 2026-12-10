// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the keys, the module filter, the requests and the results of the Visual Studio workspace target files
/// </summary>
[TestClass]
public class VSWorkspaceProjectFileTests
{
	/// <summary>
	/// Checks that the key of the arguments -Alpha -Beta with index 0 marked as used holds -Alpha, -Beta and the used index 0
	/// </summary>
	[TestMethod]
	public void CreateKeyHoldsArgumentsAlphaBetaAndUsedIndex0WhenIndex0OfAlphaBetaIsUsed()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget target = CreateProjectTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory));
		CommandLineArguments arguments = new(["-Alpha", "-Beta"]);
		arguments.MarkAsUsed(0);

		TargetKey key = VSWorkspaceProjectFile.CreateKey(target, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, arguments, new ProjectGenerationContext(true, false));

		List<string> expectedArguments = ["-Alpha", "-Beta"];
		List<string> actualArguments = [.. key.Arguments];
		CollectionAssert.AreEqual(expectedArguments, actualArguments);
		List<int> expectedUsedArgumentIndices = [0];
		List<int> actualUsedArgumentIndices = [.. key.UsedArgumentIndices];
		CollectionAssert.AreEqual(expectedUsedArgumentIndices, actualUsedArgumentIndices);
	}

	/// <summary>
	/// Checks that the key of a target holds its project and name, Win64, DebugGame, the active Win64 architectures of the target, the GenerateProjectFiles environments, a rules compile, no precompiled modules and the generation context
	/// </summary>
	[TestMethod]
	public void CreateKeyHoldsWin64DebugGameGenerateProjectFilesAndTheActiveWin64ArchitecturesOfTheTarget()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		ProjectTarget target = CreateProjectTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory));
		ProjectGenerationContext generationContext = new(true, false);

		TargetKey key = VSWorkspaceProjectFile.CreateKey(target, UnrealTargetPlatform.Win64, UnrealTargetConfiguration.DebugGame, new CommandLineArguments([]), generationContext);

		Assert.IsNotNull(key.ProjectFile);
		Assert.AreEqual(target.UnrealProjectFilePath, key.ProjectFile);
		Assert.AreEqual(target.Name, key.TargetName);
		Assert.AreEqual(UnrealTargetPlatform.Win64, key.Platform);
		Assert.AreEqual(UnrealTargetConfiguration.DebugGame, key.Configuration);
		Assert.AreEqual(UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Win64).ArchitectureConfig.ActiveArchitectures(target.UnrealProjectFilePath, target.Name).ToString(), key.Architectures.ToString());
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.DescriptorIntermediateEnvironment);
		Assert.AreEqual(UnrealIntermediateEnvironment.GenerateProjectFiles, key.RulesIntermediateEnvironment);
		Assert.IsFalse(key.SkipRulesCompile);
		Assert.IsFalse(key.UsePrecompiled);
		Assert.AreSame(generationContext, key.GenerationContext);
	}

	/// <summary>
	/// Checks that the module filter of the binaries Alpha Beta and Beta Gamma accepts Alpha and Beta of the first binary and Gamma of the second, and rejects Beta of the second
	/// </summary>
	[TestMethod]
	public void ModuleFilterAcceptsAlphaAndBetaOfTheFirstBinaryAndOnlyGammaOfTheSecondForBinariesAlphaBetaAndBetaGamma()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Beta", "Gamma"])], out _);

		Func<UEBuildBinary, UEBuildModuleCPP, bool> filter = VSWorkspaceProjectFile.CreateModuleFilter(target.Binaries);

		Assert.IsTrue(filter(target.Binaries[0], GetModule(target.Binaries[0], "Alpha")));
		Assert.IsTrue(filter(target.Binaries[0], GetModule(target.Binaries[0], "Beta")));
		Assert.IsFalse(filter(target.Binaries[1], GetModule(target.Binaries[1], "Beta")));
		Assert.IsTrue(filter(target.Binaries[1], GetModule(target.Binaries[1], "Gamma")));
	}

	/// <summary>
	/// Checks that the request of a target with the binaries Alpha Beta and Beta Gamma writes one JSON file with the modules Alpha, Beta and Gamma in that order, and returns one label of the created target without an architecture
	/// </summary>
	[TestMethod]
	public void RequestWritesModulesAlphaBetaGammaOnceAndReturnsOneLabelOfTheCreatedTargetForBinariesAlphaBetaAndBetaGamma()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Beta", "Gamma"])], out _);
		VSWorkspaceProjectFile projectFile = CreateProjectFile(rootDirectory, [CreateProjectTarget(DirectoryReference.Combine(rootDirectory, "Project"))]);

		IReadOnlyList<ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> results = Run(CreatePipeline(target, logger => new TestToolChain(logger)), CreateRequests(projectFile));

		Assert.AreEqual(1, results.Count);
		Assert.IsTrue(results[0].Succeeded, $"{results[0].CreateException ?? results[0].ConsumerException}");
		using JsonDocument document = ReadSingleJsonFile(rootDirectory);
		List<string> expectedModuleNames = ["Alpha", "Beta", "Gamma"];
		List<string> actualModuleNames = [.. document.RootElement.GetProperty("moduleToCompileSettings").EnumerateObject().Select(x => x.Name)];
		CollectionAssert.AreEqual(expectedModuleNames, actualModuleNames);
		IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels> labels = results[0].Value ?? [];
		Assert.AreEqual(1, labels.Count);
		Assert.AreEqual(target.TargetName, labels[0].TargetName);
		Assert.AreEqual(target.TargetType.ToString(), labels[0].TargetType);
		Assert.AreEqual(target.Configuration.ToString(), labels[0].Configuration);
		Assert.AreEqual(target.Platform.ToString(), labels[0].Platform);
		Assert.AreEqual(String.Empty, labels[0].Architecture);
	}

	/// <summary>
	/// Checks that a toolchain that defines a definition and the API macro of Alpha appends the definition to the defines of Alpha, Beta and Gamma, and the API macro only to Beta and Gamma, which do not hold it yet
	/// </summary>
	[TestMethod]
	public void RequestAppendsTheToolchainDefinitionToAlphaBetaAndGammaAndTheAlphaApiMacroOnlyToBetaAndGamma()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta", "Gamma"])], out _);
		string alphaApiMacro = GetModule(target.Binaries[0], "Alpha").GetEmptyApiMacros().Single();
		VSWorkspaceProjectFile projectFile = CreateProjectFile(rootDirectory, [CreateProjectTarget(DirectoryReference.Combine(rootDirectory, "Project"))]);

		IReadOnlyList<ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> results = Run(CreatePipeline(target, logger => new DefiningToolChain(alphaApiMacro, logger)), CreateRequests(projectFile));

		Assert.IsTrue(results[0].Succeeded, $"{results[0].CreateException ?? results[0].ConsumerException}");
		using JsonDocument document = ReadSingleJsonFile(rootDirectory);
		List<string> alphaDefines = GetDefines(document, "Alpha");
		Assert.AreEqual(DefiningToolChain.Definition, alphaDefines[^1]);
		Assert.AreEqual(1, alphaDefines.Count(x => x == alphaApiMacro));
		List<string> expectedTail = [DefiningToolChain.Definition, alphaApiMacro];
		foreach (string moduleName in (string[])["Beta", "Gamma"])
		{
			List<string> actualTail = [.. GetDefines(document, moduleName).TakeLast(2)];
			CollectionAssert.AreEqual(expectedTail, actualTail, moduleName);
		}
	}

	/// <summary>
	/// Checks that the request of a key and an environment with the architectures x64 and arm64 writes one file per architecture with the labels in that order, and that Alpha holds only the toolchain definition of the architecture of its file
	/// </summary>
	[TestMethod]
	public void RequestOfX64AndArm64WritesOneFilePerArchitectureWithOnlyItsToolchainDefinition()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		UEBuildTarget target = TestStubTargets.CreateStubTarget(DirectoryReference.Combine(rootDirectory, "Target"), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out _);
		VSWorkspaceProjectFile projectFile = CreateProjectFile(rootDirectory, [CreateProjectTarget(DirectoryReference.Combine(rootDirectory, "Project"))]);
		UnrealArchitectures architectures = new([UnrealArch.X64, UnrealArch.Arm64]);
		PlatformProjectGeneratorCollection generators = new();
		generators.RegisterPlatformProjectGenerator(target.Platform, new ArchitectureProjectGenerator(target.Platform, new TestLogger()), new TestLogger());
		List<ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> requests = [.. CreateRequests(projectFile, generators).Select(x => x with { Key = x.Key with { Architectures = architectures } })];

		IReadOnlyList<ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> results = Run(CreatePipeline(target, logger => new ArchitectureToolChain(logger), architectures), requests);

		Assert.IsTrue(results[0].Succeeded, $"{results[0].CreateException ?? results[0].ConsumerException}");
		List<string> expectedLabelArchitectures = [.. architectures.Architectures.Select(x => x.ToString())];
		List<string> actualLabelArchitectures = [.. (results[0].Value ?? []).Select(x => x.Architecture)];
		CollectionAssert.AreEqual(expectedLabelArchitectures, actualLabelArchitectures);
		foreach (UnrealArch architecture in architectures.Architectures)
		{
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllText(DirectoryReference.EnumerateFiles(rootDirectory, $"*_{architecture}.json").Single()));
			List<string> expectedDefinitions = [ArchitectureToolChain.GetDefinition(architecture)];
			List<string> actualDefinitions = [.. GetDefines(document, "Alpha").Where(x => x.StartsWith(ArchitectureToolChain.DefinitionPrefix, StringComparison.Ordinal))];
			CollectionAssert.AreEqual(expectedDefinitions, actualDefinitions, architecture.ToString());
		}
	}

	/// <summary>
	/// Checks that AddResults logs one warning with the target, platform and configuration of the first key and its exception when the first of two results has a Create exception, and adds only the label of the second
	/// </summary>
	[TestMethod]
	public void AddResultsLogsOneWarningForTheCreateExceptionOfTheFirstResultAndAddsOnlyTheLabelOfTheSecond()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		VSWorkspaceProjectFile projectFile = CreateProjectFile(new DirectoryReference(testRootDirectory.TemporaryDirectory), []);
		InvalidOperationException createException = new("Create failed");
		TargetKey firstKey = TestStubTargets.CreateKey("Target0", [], []);
		TargetKey secondKey = TestStubTargets.CreateKey("Target1", [], []);
		VSWorkspaceProjectFile.ExportedTargetLabels secondLabel = CreateLabel(secondKey);
		ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>[] results =
		[
			new(CreateRequest(firstKey), null, createException, null),
			new(CreateRequest(secondKey), [secondLabel], null, null),
		];
		CapturingLogger logger = new();

		projectFile.AddResults(results, logger);

		Assert.AreEqual(1, logger.Entries.Count);
		Assert.AreEqual(LogLevel.Warning, logger.Entries[0].Level);
		Assert.AreEqual($"Failed to generate include data for Target:{firstKey.TargetName}, Platform: {firstKey.Platform}, Configuration: {firstKey.Configuration}", logger.Entries[0].Message);
		Assert.AreSame(createException, logger.Entries[0].Exception);
		List<VSWorkspaceProjectFile.ExportedTargetLabels> expected = [secondLabel];
		CollectionAssert.AreEqual(expected, projectFile.ExportedTargetProjects);
	}

	/// <summary>
	/// Checks that AddResults adds the Development label, then the DebugGame label, for two successful results in that order
	/// </summary>
	[TestMethod]
	public void AddResultsAddsTheDevelopmentLabelThenTheDebugGameLabelForResultsInThatOrder()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		VSWorkspaceProjectFile projectFile = CreateProjectFile(new DirectoryReference(testRootDirectory.TemporaryDirectory), []);
		TargetKey developmentKey = TestStubTargets.CreateKey("Target", [], []);
		TargetKey debugGameKey = developmentKey with { Configuration = UnrealTargetConfiguration.DebugGame };
		VSWorkspaceProjectFile.ExportedTargetLabels developmentLabel = CreateLabel(developmentKey);
		VSWorkspaceProjectFile.ExportedTargetLabels debugGameLabel = CreateLabel(debugGameKey);
		ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>[] results =
		[
			new(CreateRequest(developmentKey), [developmentLabel], null, null),
			new(CreateRequest(debugGameKey), [debugGameLabel], null, null),
		];

		projectFile.AddResults(results, new CapturingLogger());

		List<VSWorkspaceProjectFile.ExportedTargetLabels> expected = [developmentLabel, debugGameLabel];
		CollectionAssert.AreEqual(expected, projectFile.ExportedTargetProjects);
	}

	/// <summary>
	/// Creates a Win64 Game project target in a directory
	/// </summary>
	/// <param name="rootDirectory">The directory of the target</param>
	/// <returns>The project target</returns>
	private static ProjectTarget CreateProjectTarget(DirectoryReference rootDirectory)
	{
		TestStubTargets.CreateStubTarget(rootDirectory, [], out TargetRules targetRules);
		targetRules.Type = TargetType.Game;
		return new(FileReference.Combine(rootDirectory, "Source", "TestStubEditor.Target.cs"), FileReference.Combine(rootDirectory, "TestStubEditor.vcxproj"), targetRules.ProjectFile, targetRules, [UnrealTargetPlatform.Win64], (_, _) => targetRules, (_, _, _) => targetRules);
	}

	/// <summary>
	/// Creates a stub workspace project file whose target files go to a directory
	/// </summary>
	/// <param name="rootDirectory">The root path of the project file</param>
	/// <param name="projectTargets">The targets of the project file</param>
	/// <returns>The project file</returns>
	private static VSWorkspaceProjectFile CreateProjectFile(DirectoryReference rootDirectory, ProjectTarget[] projectTargets)
	{
		VSWorkspaceProjectFile projectFile = new(FileReference.Combine(rootDirectory, "Workspace.json"), rootDirectory, rootDirectory, [], new CommandLineArguments([]), new ProjectGenerationContext(true, false)) { IsStubProject = true };
		projectFile.ProjectTargets.AddRange(projectTargets);
		return projectFile;
	}

	/// <summary>
	/// Creates the compact requests of a project file for Win64 Development
	/// </summary>
	/// <param name="projectFile">The project file</param>
	/// <param name="generators">The platform project generators, or null for none</param>
	/// <returns>The requests</returns>
	private static List<ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> CreateRequests(VSWorkspaceProjectFile projectFile, PlatformProjectGeneratorCollection? generators = null)
	{
		return projectFile.CreateRequests([UnrealTargetPlatform.Win64], [UnrealTargetConfiguration.Development], generators ?? new PlatformProjectGeneratorCollection(), JsonWriterStyle.Compact, null, VCProjectFileFormat.Default, null, new TestLogger());
	}

	/// <summary>
	/// Creates a request of a key that needs no module environments and returns no labels
	/// </summary>
	/// <param name="key">The key</param>
	/// <returns>The request</returns>
	private static ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>> CreateRequest(TargetKey key)
	{
		return new(key, null, (model, modules) => []);
	}

	/// <summary>
	/// Creates the label of a key's target, configuration and platform without an architecture
	/// </summary>
	/// <param name="key">The key</param>
	/// <returns>The label</returns>
	private static VSWorkspaceProjectFile.ExportedTargetLabels CreateLabel(TargetKey key)
	{
		return new(key.TargetName, TargetType.Game.ToString(), $"{key.TargetName}.Target.cs", String.Empty, key.Configuration.ToString(), key.Platform.ToString(), String.Empty);
	}

	/// <summary>
	/// Creates a pipeline that returns a target for every key, with a global step that returns a stub environment and a toolchain
	/// </summary>
	/// <param name="target">The target of every key</param>
	/// <param name="createToolChain">Creates the toolchain of the global step</param>
	/// <param name="architectures">The architectures of the stub environment, or null to keep its own</param>
	/// <returns>The pipeline</returns>
	private static ProjectTargetPipeline CreatePipeline(UEBuildTarget target, Func<ILogger, UEToolChain> createToolChain, UnrealArchitectures? architectures = null)
	{
		return new(new CommandLineArguments([]))
		{
			CreateTarget = (key, logger) => target,
			CreateGlobalEnvironment = (target, builder, logger) =>
			{
				CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
				environment.Architectures = architectures ?? environment.Architectures;
				return new(environment, createToolChain(logger));
			},
		};
	}

	/// <summary>
	/// Runs requests with a new builder and no progress callback
	/// </summary>
	/// <param name="pipeline">The pipeline</param>
	/// <param name="requests">The requests</param>
	/// <returns>The results</returns>
	private static IReadOnlyList<ProjectTargetResult<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> Run(ProjectTargetPipeline pipeline, IReadOnlyList<ProjectTargetRequest<IReadOnlyList<VSWorkspaceProjectFile.ExportedTargetLabels>>> requests)
	{
		return pipeline.Run(requests, new NullActionGraphBuilder(new TestLogger()), null, new TestLogger());
	}

	/// <summary>
	/// Parses the only JSON file directly in a directory
	/// </summary>
	/// <param name="directory">The directory</param>
	/// <returns>The parsed file</returns>
	private static JsonDocument ReadSingleJsonFile(DirectoryReference directory)
	{
		return JsonDocument.Parse(FileReference.ReadAllText(DirectoryReference.EnumerateFiles(directory, "*.json").Single()));
	}

	/// <summary>
	/// Gets the defines of a module of a target JSON file
	/// </summary>
	/// <param name="document">The parsed target file</param>
	/// <param name="moduleName">The name of the module</param>
	/// <returns>The defines, in file order</returns>
	private static List<string> GetDefines(JsonDocument document, string moduleName)
	{
		return [.. document.RootElement.GetProperty("moduleToCompileSettings").GetProperty(moduleName).GetProperty("defines").EnumerateArray().Select(x => x.GetString() ?? String.Empty)];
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
	/// Toolchain whose global arguments define a definition and an API macro
	/// </summary>
	private sealed class DefiningToolChain : TestToolChain
	{
		/// <summary>
		/// The definition of the global arguments
		/// </summary>
		public const string Definition = "TOOLCHAIN_DEFINITION=1";

		private readonly string _apiMacro;

		/// <summary>
		/// Creates the toolchain
		/// </summary>
		/// <param name="apiMacro">The API macro that the global arguments also define</param>
		/// <param name="logger">Logger for output</param>
		public DefiningToolChain(string apiMacro, ILogger logger) : base(logger)
		{
			_apiMacro = apiMacro;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment)
		{
			return [$"/D{Definition}", $"/D{_apiMacro}"];
		}
	}

	/// <summary>
	/// Toolchain whose global arguments define each architecture of an environment
	/// </summary>
	private sealed class ArchitectureToolChain : TestToolChain
	{
		/// <summary>
		/// The start of the definition of an architecture
		/// </summary>
		public const string DefinitionPrefix = "ARCHITECTURE_";

		/// <summary>
		/// Creates the toolchain
		/// </summary>
		/// <param name="logger">Logger for output</param>
		public ArchitectureToolChain(ILogger logger) : base(logger)
		{
		}

		/// <summary>
		/// Gets the definition of an architecture
		/// </summary>
		/// <param name="architecture">The architecture</param>
		/// <returns>The definition</returns>
		public static string GetDefinition(UnrealArch architecture) => $"{DefinitionPrefix}{architecture}=1";

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment) => [.. compileEnvironment.Architectures.Architectures.Select(x => $"/D{GetDefinition(x)}")];
	}

	/// <summary>
	/// Platform project generator without Visual Studio support, so each architecture of a target gets its own file name
	/// </summary>
	/// <param name="platform">The platform of the generator</param>
	/// <param name="logger">Logger for output</param>
	private sealed class ArchitectureProjectGenerator(UnrealTargetPlatform platform, ILogger logger) : PlatformProjectGenerator(logger)
	{
		/// <inheritdoc/>
		public override IEnumerable<UnrealTargetPlatform> GetPlatforms() => [platform];

		/// <inheritdoc/>
		public override bool HasVisualStudioSupport(VSSettings inVSSettings) => false;
	}

	/// <summary>
	/// Logger that records the level, the formatted message and the exception of each entry
	/// </summary>
	private sealed class CapturingLogger : ILogger
	{
		/// <summary>
		/// The level, the message and the exception of each entry, in log order
		/// </summary>
		public List<(LogLevel Level, string Message, Exception? Exception)> Entries { get; } = [];

		/// <inheritdoc/>
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;

		/// <inheritdoc/>
		public bool IsEnabled(LogLevel logLevel) => true;

		/// <inheritdoc/>
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Entries.Add((logLevel, formatter(state, exception), exception));
	}
}
