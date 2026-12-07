// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the compile environments that project file generation and QueryMode TargetDetails create for a target
/// </summary>
[TestClass]
public class TargetCompileEnvironmentsTests
{
	/// <summary>
	/// Checks that a module the filter rejects gets no environment and still reports progress
	/// </summary>
	[TestMethod]
	public void CreateModuleEnvironmentsSkipsBetaListedInAlphaBinaryAndReportsProgressForAllThreeModules()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Gamma"])], out _);
		UEBuildModuleCPP beta = target.Binaries[0].Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == "Beta");
		beta.Binary = target.Binaries[1];

		int progressCount = 0;
		TargetModuleEnvironmentOptions options = new(TargetModuleEnvironmentOptions.TargetDetails.Filter, () => Interlocked.Increment(ref progressCount));
		List<TargetModuleEnvironment> environments = TargetCompileEnvironments.CreateModuleEnvironments(target, CreateGlobalCompileEnvironment(), new NullActionGraphBuilder(new TestLogger()), options, new TestLogger());

		Assert.AreEqual(target.Binaries.Sum(x => x.Modules.OfType<UEBuildModuleCPP>().Count()), progressCount);
		List<UEBuildModuleCPP> expected = [.. target.Binaries.SelectMany(x => x.Modules.OfType<UEBuildModuleCPP>()).Where(x => x != beta)];
		List<UEBuildModuleCPP> actual = [.. environments.Select(x => x.Module)];
		CollectionAssert.AreEqual(expected, actual);
	}

	/// <summary>
	/// Checks that the environments come back in binary order, then in module order within each binary
	/// </summary>
	[TestMethod]
	public void CreateModuleEnvironmentsReturnsFourModulesOfTwoBinariesInBinaryThenModuleOrder()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Delta", "Alpha"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Charlie", "Bravo"])], out _);

		List<TargetModuleEnvironment> environments = TargetCompileEnvironments.CreateModuleEnvironments(target, CreateGlobalCompileEnvironment(), null, TargetModuleEnvironmentOptions.TargetDetails, new TestLogger());

		List<(UEBuildBinary, UEBuildModuleCPP)> expected = [.. target.Binaries.SelectMany(binary => binary.Modules.OfType<UEBuildModuleCPP>().Select(module => (binary, module)))];
		List<(UEBuildBinary, UEBuildModuleCPP)> actual = [.. environments.Select(x => (x.Binary, x.Module))];
		CollectionAssert.AreEqual(expected, actual);
	}

	/// <summary>
	/// Checks that each module gets the environment of the binary that lists it
	/// </summary>
	[TestMethod]
	public void CreateModuleEnvironmentsGivesAlphaTheDllEnvironmentAndBravoTheStaticLibraryEnvironment()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"]), (UEBuildBinaryType.StaticLibrary, ["Bravo"])], out _);
		CppCompileEnvironment globalCompileEnvironment = CreateGlobalCompileEnvironment();

		List<TargetModuleEnvironment> environments = TargetCompileEnvironments.CreateModuleEnvironments(target, globalCompileEnvironment, null, TargetModuleEnvironmentOptions.TargetDetails, new TestLogger());

		Assert.AreEqual(target.Binaries.Count, environments.Count);
		foreach (TargetModuleEnvironment environment in environments)
		{
			CppCompileEnvironment binaryCompileEnvironment = environment.Binary.CreateBinaryCompileEnvironment(globalCompileEnvironment);
			Assert.AreEqual(binaryCompileEnvironment.IsBuildingDLL, environment.CompileEnvironment.IsBuildingDLL, environment.Module.Name);
			Assert.AreEqual(binaryCompileEnvironment.IsBuildingLibrary, environment.CompileEnvironment.IsBuildingLibrary, environment.Module.Name);
		}
	}

	/// <summary>
	/// Checks that TargetDetails creates no shared PCHs when the target rules disable bUseSharedPCHs
	/// </summary>
	[TestMethod]
	public void ShouldCreateSharedPCHsIsFalseForTargetDetailsWhenUseSharedPCHsIsFalse()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
		rules.bUseSharedPCHs = false;

		Assert.IsFalse(TargetCompileEnvironments.ShouldCreateSharedPCHs(target.Rules, TargetGlobalEnvironmentOptions.TargetDetails));
	}

	/// <summary>
	/// Checks that TargetDetails creates shared PCHs when the target rules enable bUseSharedPCHs
	/// </summary>
	[TestMethod]
	public void ShouldCreateSharedPCHsIsTrueForTargetDetailsWhenUseSharedPCHsIsTrue()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
		rules.bUseSharedPCHs = true;

		Assert.IsTrue(TargetCompileEnvironments.ShouldCreateSharedPCHs(target.Rules, TargetGlobalEnvironmentOptions.TargetDetails));
	}

	/// <summary>
	/// Checks that project file generation creates shared PCHs even when the target rules disable bUseSharedPCHs
	/// </summary>
	[TestMethod]
	public void ShouldCreateSharedPCHsIsTrueForProjectFilesWhenUseSharedPCHsIsFalse()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
		rules.bUseSharedPCHs = false;

		Assert.IsTrue(TargetCompileEnvironments.ShouldCreateSharedPCHs(target.Rules, TargetGlobalEnvironmentOptions.ForProjectFiles(target)));
	}

	/// <summary>
	/// Checks that the PCH include comes first in the forced includes and that the include paths and definitions stay out of the compiler arguments
	/// </summary>
	[TestMethod]
	public void CreateCompileSettingsPutsPchIncludeAtIndex0AndLeavesTwoIncludePathsAndOneDefinitionOutOfCompilerArgs()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		CppCompileEnvironment environment = CreateGlobalCompileEnvironment();
		environment.PrecompiledHeaderAction = PrecompiledHeaderAction.Include;
		FileReference precompiledHeaderIncludeFilename = FileReference.Combine(rootDirectory, "SharedPCH.Test.h");
		environment.PrecompiledHeaderIncludeFilename = precompiledHeaderIncludeFilename;
		environment.ForceIncludeFiles.Add(FileItem.GetItemByFileReference(FileReference.Combine(rootDirectory, "Definitions.Test.h")));
		environment.UserIncludePaths.Add(DirectoryReference.Combine(rootDirectory, "Public"));
		environment.SystemIncludePaths.Add(DirectoryReference.Combine(rootDirectory, "ThirdParty"));
		environment.Definitions.Add("TEST_DEFINITION=1");
		List<string> forcedIncludes = [.. environment.ForceIncludeFiles.Select(x => x.ToString())];
		List<string> includePaths = [.. environment.UserIncludePaths.Concat(environment.SystemIncludePaths).Select(x => x.ToString())];
		EchoToolChain toolChain = new(new TestLogger());
		const string WindowsSdkVersion = "10.0.0.0";

		TargetIntellisenseInfo.CompileSettings settings = TargetCompileEnvironments.CreateCompileSettings(environment, toolChain, WindowsSdkVersion);

		List<string> expectedForcedIncludes = [precompiledHeaderIncludeFilename.ToString(), .. forcedIncludes];
		CollectionAssert.AreEqual(expectedForcedIncludes, settings.ForcedIncludes);
		CollectionAssert.AreEqual(includePaths, settings.IncludePaths);
		CollectionAssert.AreEqual(environment.Definitions, settings.Defines);
		List<string> expectedCompilerArgs = [.. settings.ForcedIncludes.Select(x => EchoToolChain.ForcedIncludePrefix + x)];
		CollectionAssert.AreEqual(expectedCompilerArgs, settings.CompilerArgs);
		CollectionAssert.AreEqual(settings.CompilerArgs, settings.CompilerAdditionalArgs["c"]);
		CollectionAssert.AreEqual(settings.CompilerArgs, settings.CompilerAdditionalArgs["cpp"]);
		Assert.AreEqual(WindowsSdkVersion, settings.WindowsSdkVersion);
	}

	/// <summary>
	/// Checks that an environment that includes a PCH without a PCH file name is rejected
	/// </summary>
	[TestMethod]
	public void CreateCompileSettingsThrowsBuildExceptionForPchIncludeWithoutFileName()
	{
		CppCompileEnvironment environment = CreateGlobalCompileEnvironment();
		environment.PrecompiledHeaderAction = PrecompiledHeaderAction.Include;

		Assert.ThrowsExactly<BuildException>(() => TargetCompileEnvironments.CreateCompileSettings(environment, new EchoToolChain(new TestLogger()), null));
	}

	/// <summary>
	/// Creates a global compile environment for Win64 Development
	/// </summary>
	/// <returns>The environment</returns>
	private static CppCompileEnvironment CreateGlobalCompileEnvironment()
	{
		return new CppCompileEnvironment(UnrealTargetPlatform.Win64, CppConfiguration.Development, new UnrealArchitectures(UnrealArch.X64), SourceFileMetadataCache.CreateHierarchy(null, new TestLogger()));
	}

	/// <summary>
	/// Creates a TestStubEditor target with one binary per entry, without the engine modules
	/// </summary>
	/// <param name="rootDirectory">Directory for the project and its intermediates</param>
	/// <param name="binaries">Type and module names of each binary; the first module is the primary module</param>
	/// <param name="targetRules">Receives the rules of the target</param>
	/// <returns>The target</returns>
	private static UEBuildTarget CreateStubTarget(DirectoryReference rootDirectory, (UEBuildBinaryType Type, string[] ModuleNames)[] binaries, out TargetRules targetRules)
	{
		ILogger logger = new TestLogger();
		DirectoryReference sourceDirectory = DirectoryReference.Combine(rootDirectory, "Source");
		DirectoryReference.CreateDirectory(sourceDirectory);
		FileReference.Copy(FileReference.Combine(TestDirs.Stubs, "TargetStubs", "TestStubEditor.Target.ubttest"), FileReference.Combine(sourceDirectory, "TestStubEditor.Target.cs"));
		foreach (string moduleName in binaries.SelectMany(x => x.ModuleNames))
		{
			DirectoryReference moduleDirectory = DirectoryReference.Combine(sourceDirectory, moduleName);
			DirectoryReference.CreateDirectory(moduleDirectory);
			FileReference.WriteAllText(FileReference.Combine(moduleDirectory, $"{moduleName}.Build.cs"), GetModuleRulesSource(moduleName));
		}
		FileReference projectFile = FileReference.Combine(rootDirectory, $"TestStub_{Guid.NewGuid():N}.uproject");
		FileReference.Copy(FileReference.Combine(TestDirs.Stubs, "UprojectStubs", "TestStub.uproject.ubttest"), projectFile);

		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(projectFile, "TestStubEditor", false, false, false, null, false, logger);
		targetRules = rulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, projectFile, null, logger);
		ReadOnlyTargetRules readOnlyTargetRules = new(targetRules);
		UEBuildTarget target = new(new TargetDescriptor(projectFile, "TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, new UnrealArchitectures(UnrealArch.X64), null), readOnlyTargetRules, rulesAssembly);

		foreach ((UEBuildBinaryType binaryType, string[] moduleNames) in binaries)
		{
			List<UEBuildModuleCPP> modules = [];
			foreach (string moduleName in moduleNames)
			{
				DirectoryReference intermediateDirectory = DirectoryReference.Combine(rootDirectory, "Intermediate", moduleName);
				UEBuildModuleCPP module = new(rulesAssembly.CreateModuleRules(moduleName, readOnlyTargetRules, [], logger), intermediateDirectory, intermediateDirectory, null, logger);
				module.RecursivelyCreateModules((name, referenceChain) => throw new BuildException("Unexpected module {0}", name), [], logger);
				modules.Add(module);
			}

			UEBuildBinary binary = new(binaryType, [FileReference.Combine(rootDirectory, "Binaries", moduleNames[0])], DirectoryReference.Combine(rootDirectory, "Intermediate", moduleNames[0]), false, false, false, modules[0], false);
			foreach (UEBuildModuleCPP module in modules)
			{
				binary.AddModule(module);
				module.Binary = binary;
			}
			target.Binaries.Add(binary);
		}
		return target;
	}

	/// <summary>
	/// Creates the source of module rules without dependencies or PCHs
	/// </summary>
	/// <param name="moduleName">Name of the module</param>
	/// <returns>The source of the .Build.cs file</returns>
	private static string GetModuleRulesSource(string moduleName)
	{
		return $"using UnrealBuildTool;\n\npublic class {moduleName} : ModuleRules\n{{\n\tpublic {moduleName}(ReadOnlyTargetRules target) : base(target)\n\t{{\n\t\tPCHUsage = PCHUsageMode.NoPCHs;\n\t}}\n}}\n";
	}

	/// <summary>
	/// Toolchain that echoes the include paths, definitions and forced includes of an environment as compiler arguments
	/// </summary>
	private sealed class EchoToolChain : TestToolChain
	{
		/// <summary>
		/// Prefix of a forced include argument
		/// </summary>
		public const string ForcedIncludePrefix = "/FI";

		/// <summary>
		/// Creates the toolchain
		/// </summary>
		/// <param name="logger">Logger for output</param>
		public EchoToolChain(ILogger logger) : base(logger)
		{
		}

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment) => GetArgs(compileEnvironment);

		/// <inheritdoc/>
		public override IEnumerable<string> GetCCommandLineArgs(CppCompileEnvironment compileEnvironment) => GetArgs(compileEnvironment);

		/// <inheritdoc/>
		public override IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment compileEnvironment) => GetArgs(compileEnvironment);

		/// <summary>
		/// Formats the include paths, definitions and forced includes of an environment
		/// </summary>
		/// <param name="compileEnvironment">The environment</param>
		/// <returns>One argument for each value</returns>
		private static IEnumerable<string> GetArgs(CppCompileEnvironment compileEnvironment)
		{
			return compileEnvironment.UserIncludePaths.Concat(compileEnvironment.SystemIncludePaths).Select(x => $"/I{x}").Concat(compileEnvironment.Definitions.Select(x => $"/D{x}")).Concat(compileEnvironment.ForceIncludeFiles.Select(x => ForcedIncludePrefix + x));
		}
	}
}
