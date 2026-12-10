// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha", "Beta"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Gamma"])], out _);
		UEBuildModuleCPP beta = target.Binaries[0].Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == "Beta");
		beta.Binary = target.Binaries[1];

		int progressCount = 0;
		TargetModuleEnvironmentOptions options = new(TargetModuleEnvironmentOptions.TargetDetails.Filter, () => Interlocked.Increment(ref progressCount));
		List<TargetModuleEnvironment> environments = TargetCompileEnvironments.CreateModuleEnvironments(target, TestStubTargets.CreateGlobalCompileEnvironment(), new NullActionGraphBuilder(new TestLogger()), options, new TestLogger());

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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Delta", "Alpha"]), (UEBuildBinaryType.DynamicLinkLibrary, ["Charlie", "Bravo"])], out _);

		List<TargetModuleEnvironment> environments = TargetCompileEnvironments.CreateModuleEnvironments(target, TestStubTargets.CreateGlobalCompileEnvironment(), null, TargetModuleEnvironmentOptions.TargetDetails, new TestLogger());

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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"]), (UEBuildBinaryType.StaticLibrary, ["Bravo"])], out _);
		CppCompileEnvironment globalCompileEnvironment = TestStubTargets.CreateGlobalCompileEnvironment();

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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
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
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, ["Alpha"])], out TargetRules rules);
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
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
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
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
		environment.PrecompiledHeaderAction = PrecompiledHeaderAction.Include;

		Assert.ThrowsExactly<BuildException>(() => TargetCompileEnvironments.CreateCompileSettings(environment, new EchoToolChain(new TestLogger()), null));
	}

	/// <summary>
	/// Checks that the settings list the PCH include first while the module environment keeps its one forced include
	/// </summary>
	[TestMethod]
	public void CreateCompileSettingsListsPchIncludeFirstAndLeavesOneForceIncludeInModuleEnvironment()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testRootDirectory.TemporaryDirectory);
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
		environment.PrecompiledHeaderAction = PrecompiledHeaderAction.Include;
		FileReference precompiledHeaderIncludeFilename = FileReference.Combine(rootDirectory, "SharedPCH.Test.h");
		environment.PrecompiledHeaderIncludeFilename = precompiledHeaderIncludeFilename;
		FileItem forceInclude = FileItem.GetItemByFileReference(FileReference.Combine(rootDirectory, "Definitions.Test.h"));
		environment.ForceIncludeFiles.Add(forceInclude);

		TargetIntellisenseInfo.CompileSettings settings = TargetCompileEnvironments.CreateCompileSettings(environment, new EchoToolChain(new TestLogger()), null);

		List<FileItem> expectedForceIncludeFiles = [forceInclude];
		CollectionAssert.AreEqual(expectedForceIncludeFiles, environment.ForceIncludeFiles);
		List<string> expectedForcedIncludes = [precompiledHeaderIncludeFilename.ToString(), forceInclude.ToString()];
		CollectionAssert.AreEqual(expectedForcedIncludes, settings.ForcedIncludes);
	}

	/// <summary>
	/// Checks that the toolchain defines hold the definitions and undefinitions of the global and C++ arguments in argument order, without the duplicate, the empty text, the C definition and the environment definition
	/// </summary>
	[TestMethod]
	public void CreateToolchainDefinesReturnsFiveDefinitionsAndTwoUndefinitionsInArgumentOrder()
	{
		List<string> globalArgs = [];
		VCToolChain.AddDefinition(globalArgs, "ALPHA=1");
		VCToolChain.AddDefinition(globalArgs, "BETA=A B");
		string alphaDefinition = globalArgs[0].Substring("/D".Length);
		string betaDefinition = globalArgs[1].Substring("/D".Length);
		globalArgs.AddRange(["-D\"GAMMA=1\"", "-D\"\"", "/FIForced.h", "/UEPSILON"]);
		List<string> cppArgs = ["-D\"QUOTED=\\\"A B\\\"\"", "/D", "DELTA", "-UZETA"];
		VCToolChain.AddDefinition(cppArgs, "ALPHA=1");
		List<string> argsForC = [];
		VCToolChain.AddDefinition(argsForC, "C_ONLY=1");
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();
		environment.Definitions.Add("ENVIRONMENT=1");

		ToolchainDefines defines = TargetCompileEnvironments.CreateToolchainDefines(environment, new DefinitionToolChain(globalArgs, cppArgs, argsForC, new TestLogger()));

		Assert.AreEqual("BETA=\"A B\"", betaDefinition);
		List<string> expectedDefinitions = [alphaDefinition, betaDefinition, "GAMMA=1", "QUOTED=\\\"A B\\\"", "DELTA"];
		List<string> actualDefinitions = [.. defines.Definitions];
		CollectionAssert.AreEqual(expectedDefinitions, actualDefinitions);
		List<string> expectedUndefinitions = ["EPSILON", "ZETA"];
		List<string> actualUndefinitions = [.. defines.Undefinitions];
		CollectionAssert.AreEqual(expectedUndefinitions, actualUndefinitions);
		List<string> expectedEnvironmentDefinitions = ["ENVIRONMENT=1"];
		CollectionAssert.AreEqual(expectedEnvironmentDefinitions, environment.Definitions);
	}

	/// <summary>
	/// Checks that the toolchain defines hold the machine options of the global and C++ arguments in argument order, with the repeat of -mavx after -mno-avx, and without the -mllvm option, the dependency option -MD and the C machine option
	/// </summary>
	[TestMethod]
	public void CreateToolchainDefinesReturnsFourMachineOptionsInArgumentOrder()
	{
		List<string> globalArgs = ["-mavx", "-mllvm -asan-globals=0", "-MD", "-mno-avx"];
		List<string> cppArgs = ["-mavx", "-march=armv8.2-a+crypto"];
		List<string> argsForC = ["-mcx16"];
		CppCompileEnvironment environment = TestStubTargets.CreateGlobalCompileEnvironment();

		ToolchainDefines defines = TargetCompileEnvironments.CreateToolchainDefines(environment, new DefinitionToolChain(globalArgs, cppArgs, argsForC, new TestLogger()));

		List<string> expectedMachineOptions = [globalArgs[0], globalArgs[3], cppArgs[0], cppArgs[1]];
		List<string> actualMachineOptions = [.. defines.MachineOptions];
		CollectionAssert.AreEqual(expectedMachineOptions, actualMachineOptions);
	}

	/// <summary>
	/// Checks that the toolchain defines of an environment with the architectures arm64 and x64 hold only the architecture definition of arm64
	/// </summary>
	[TestMethod]
	public void CreateToolchainDefinesReturnsOnlyTheArm64DefinitionForArm64AndX64()
	{
		CppCompileEnvironment environment = new(UnrealTargetPlatform.Mac, CppConfiguration.Development, new UnrealArchitectures([UnrealArch.Arm64, UnrealArch.X64]), SourceFileMetadataCache.CreateHierarchy(null, new TestLogger()));

		ToolchainDefines defines = TargetCompileEnvironments.CreateToolchainDefines(environment, new ArchitectureToolChain(new TestLogger()));

		List<string> expectedDefinitions = [ArchitectureToolChain.GetDefinition(UnrealArch.Arm64)];
		List<string> actualDefinitions = [.. defines.Definitions];
		CollectionAssert.AreEqual(expectedDefinitions, actualDefinitions);
	}

	/// <summary>
	/// Toolchain whose global arguments define the single architecture of an environment and echo its definitions, and which throws for an environment with several architectures
	/// </summary>
	private sealed class ArchitectureToolChain : TestToolChain
	{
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
		public static string GetDefinition(UnrealArch architecture) => $"ARCHITECTURE_{architecture}=1";

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment) => [$"/D{GetDefinition(compileEnvironment.Architectures.SingleArchitecture)}", .. compileEnvironment.Definitions.Select(x => $"/D{x}")];
	}

	/// <summary>
	/// Toolchain with fixed global, C++ and C arguments, which also echoes the definitions of an environment in its global arguments
	/// </summary>
	private sealed class DefinitionToolChain : TestToolChain
	{
		private readonly IReadOnlyList<string> _globalArgs;
		private readonly IReadOnlyList<string> _cppArgs;
		private readonly IReadOnlyList<string> _argsForC;

		/// <summary>
		/// Creates the toolchain
		/// </summary>
		/// <param name="globalArgs">The global arguments</param>
		/// <param name="cppArgs">The C++ arguments</param>
		/// <param name="argsForC">The C arguments</param>
		/// <param name="logger">Logger for output</param>
		public DefinitionToolChain(IReadOnlyList<string> globalArgs, IReadOnlyList<string> cppArgs, IReadOnlyList<string> argsForC, ILogger logger) : base(logger)
		{
			_globalArgs = globalArgs;
			_cppArgs = cppArgs;
			_argsForC = argsForC;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> GetGlobalCommandLineArgs(CppCompileEnvironment compileEnvironment) => _globalArgs.Concat(compileEnvironment.Definitions.Select(x => $"/D{x}"));

		/// <inheritdoc/>
		public override IEnumerable<string> GetCPPCommandLineArgs(CppCompileEnvironment compileEnvironment) => _cppArgs;

		/// <inheritdoc/>
		public override IEnumerable<string> GetCCommandLineArgs(CppCompileEnvironment compileEnvironment) => _argsForC;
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
