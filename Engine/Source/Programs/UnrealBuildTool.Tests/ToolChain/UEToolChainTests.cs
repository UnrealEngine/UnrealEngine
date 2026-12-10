// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;
using UnrealBuildTool.XcodeProjectXcconfig;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the root folders that the global environment of a target sets, and for the debugger source maps and the PGO path translations that hold them
/// </summary>
[TestClass]
public class UEToolChainTests
{
	private const string TargetName = "TestStub";

	// The test environment registers these platforms on every host
	private static readonly UnrealTargetPlatform[] s_schemePlatforms = [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Android];

	/// <summary>
	/// Checks that the source map of the host platform project generation rules of the TestStub game with bUseVFS holds every root folder that SetUpGlobalEnvironment sets for a host platform build of TestStub with its project, in CppRootPaths order
	/// </summary>
	[TestMethod]
	public void SourceMapHoldsEveryGlobalRootFolder()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		TargetRules generationRules = CreateGenerationRules(testDirectory);

		Dictionary<DirectoryReference, DirectoryReference> sourceFileMap = ProjectFileGenerator.GenerateSourceMap(generationRules, generationRules.ProjectFile);

		CollectionAssert.AreEqual(GetGlobalRootFolders(generationRules.ProjectFile, generationRules.Platform), sourceFileMap.Select(x => (x.Key, x.Value)).ToList());
	}

	/// <summary>
	/// Checks that the Android source map, from the host platform project generation rules of the TestStub game with bUseVFS, whose project builds Android for arm64 alone, for an Android architecture other than the active one, holds every root folder that SetUpGlobalEnvironment sets for an Android build of TestStub with that architecture
	/// </summary>
	[TestMethod]
	public void AndroidSourceMapHoldsAndroidRootFolders()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		TargetRules generationRules = CreateGenerationRules(testDirectory, "[/Script/AndroidRuntimeSettings.AndroidRuntimeSettings]\nbBuildForArm64=True\nbBuildForX8664=False\n");
		UnrealArchitectureConfig architectureConfig = UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.Android);
		UnrealArchitectures activeArchitectures = architectureConfig.ActiveArchitectures(generationRules.ProjectFile, TargetName);
		UnrealArchitectures architectures = new(architectureConfig.AllSupportedArchitectures.Architectures.First(x => !activeArchitectures.Contains(x)));

		Dictionary<DirectoryReference, DirectoryReference> sourceFileMap = ProjectFileGenerator.GenerateSourceMap(generationRules, generationRules.ProjectFile, UnrealTargetPlatform.Android, architectures);

		CollectionAssert.AreEqual(GetGlobalRootFolders(generationRules.ProjectFile, UnrealTargetPlatform.Android, architectures), sourceFileMap.Select(x => (x.Key, x.Value)).ToList());
	}

	/// <summary>
	/// Checks that the LLDBInit of the Win64 and the Android scheme, from the host platform project generation rules of the TestStub game with bUseVFS, holds every root folder that SetUpGlobalEnvironment sets for a build of TestStub with its project for the platform of the scheme, in CppRootPaths order
	/// </summary>
	[TestMethod]
	public void LLDBInitOfEachPlatformHoldsItsGlobalRootFolders()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		TargetRules generationRules = CreateGenerationRules(testDirectory);

		foreach (UnrealTargetPlatform platform in s_schemePlatforms)
		{
			List<string> sourceMappings = XcodeSchemeFile.GetSourceMappings(generationRules, generationRules.ProjectFile, platform);

			CollectionAssert.AreEqual(GetGlobalRootFolders(generationRules.ProjectFile, platform), sourceMappings.Select(ParseSourceMapping).ToList(), platform.ToString());
		}
	}

	/// <summary>
	/// Checks that the Mac LLDBInit of the TestStub game with bUseVFS, whose project supports and builds Mac universal by default, holds every root folder that SetUpGlobalEnvironment sets for a Mac build of TestStub for the host architecture alone
	/// </summary>
	[TestMethod]
	public void UniversalMacLLDBInitHoldsHostRootFolders()
	{
		if (!OperatingSystem.IsMacOS())
		{
			Assert.Inconclusive("The Mac platform is only registered on a Mac host");
		}
		using SafeTestDirectory testDirectory = TestDirs.Create();
		TargetRules generationRules = CreateGenerationRules(testDirectory, "[/Script/MacTargetPlatform.MacTargetSettings]\nTargetArchitecture=MacTargetArchitectureUniversal\nDefaultArchitecture=MacTargetArchitectureUniversal\n");
		Assert.IsTrue(UnrealArchitectureConfig.ForPlatform(UnrealTargetPlatform.Mac).ActiveArchitectures(generationRules.ProjectFile, TargetName).bIsMultiArch);

		List<string> sourceMappings = XcodeSchemeFile.GetSourceMappings(generationRules, generationRules.ProjectFile, UnrealTargetPlatform.Mac);

		CollectionAssert.AreEqual(GetGlobalRootFolders(generationRules.ProjectFile, UnrealTargetPlatform.Mac, new UnrealArchitectures(UnrealArch.Host.Value)), sourceMappings.Select(ParseSourceMapping).ToList());
	}

	/// <summary>
	/// Checks that the PGO path translation of a Win64 PGO profile or PGO optimize build of TestStub with its project maps the local and the virtual directory of every root folder that SetUpGlobalEnvironment sets for that build to the upper case name of the virtual directory
	/// </summary>
	/// <param name="pgoProfile">Whether the build is a PGO profile build</param>
	/// <param name="pgoOptimize">Whether the build is a PGO optimize build</param>
	[TestMethod]
	[DataRow(true, false)]
	[DataRow(false, true)]
	public void PgoPathTranslationHoldsEveryGlobalRootFolder(bool pgoProfile, bool pgoOptimize)
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference? projectFile = CreateGenerationRules(testDirectory).ProjectFile;

		string translation = GetPgoPathTranslation(projectFile, null, pgoProfile, pgoOptimize, null);

		List<string> expected = [.. GetGlobalRootFolders(projectFile, UnrealTargetPlatform.Win64).SelectMany(GetPgoPathTranslations)];
		CollectionAssert.AreEquivalent(expected, translation.Split(';'));
	}

	/// <summary>
	/// Checks that the PGO path translation of a Win64 build of TestStub with its project without PGO maps the local and the virtual directory of only the root and the project folder that SetUpGlobalEnvironment sets for that build to the upper case name of the virtual directory
	/// </summary>
	[TestMethod]
	public void PgoPathTranslationWithoutPgoHoldsRootAndProjectFolders()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference? projectFile = CreateGenerationRules(testDirectory).ProjectFile;

		string translation = GetPgoPathTranslation(projectFile, null, false, false, null);

		List<string> expected = [.. GetGlobalRootFolders(projectFile, UnrealTargetPlatform.Win64).Where(x => x.Local == Unreal.RootDirectory || x.Local == projectFile!.Directory).SelectMany(GetPgoPathTranslations)];
		CollectionAssert.AreEquivalent(expected, translation.Split(';'));
	}

	/// <summary>
	/// Checks that the PGO path translation of a Win64 x64 PGO profile build of TestStub with its project, added to the translation of a Win64 arm64 PGO profile build, holds the translations of both builds
	/// </summary>
	[TestMethod]
	public void PgoPathTranslationKeepsInheritedTranslations()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference? projectFile = CreateGenerationRules(testDirectory).ProjectFile;
		string inheritedTranslation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.Arm64), true, false, null);

		string translation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.X64), true, false, inheritedTranslation);

		List<string> expected = [.. inheritedTranslation.Split(';').Union(GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.X64), true, false, null).Split(';'))];
		CollectionAssert.AreEquivalent(expected, translation.Split(';'));
	}

	/// <summary>
	/// Checks that no path in the PGO path translation of a Win64 x64 PGO profile build of TestStub with its project, added to the upper case translation of a Win64 arm64 PGO profile build, starts a longer path that comes after it, ignoring case
	/// </summary>
	[TestMethod]
	public void PgoPathTranslationPutsInnerPathsFirst()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference? projectFile = CreateGenerationRules(testDirectory).ProjectFile;
		string inheritedTranslation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.Arm64), true, false, null).ToUpperInvariant();

		string translation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.X64), true, false, inheritedTranslation);

		List<string> paths = [.. translation.Split(';').Select(x => x.Split('=')[0])];
		for (int index = 0; index < paths.Count; index++)
		{
			string? innerPath = paths.Skip(index + 1).FirstOrDefault(x => x.Length > paths[index].Length && x.StartsWith(paths[index], StringComparison.OrdinalIgnoreCase));
			Assert.IsNull(innerPath, $"{paths[index]} comes before {innerPath}");
		}
	}

	/// <summary>
	/// Checks that the restore of the makefile environment that holds the PGO path translation of a Win64 arm64 PGO profile build of TestStub with its project, while the process holds the translation of a Win64 x64 PGO profile build, holds the translations of both builds
	/// </summary>
	[TestMethod]
	public void RestoredPgoPathTranslationKeepsProcessTranslations()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		FileReference? projectFile = CreateGenerationRules(testDirectory).ProjectFile;
		string processTranslation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.X64), true, false, null);
		string savedTranslation = GetPgoPathTranslation(projectFile, new UnrealArchitectures(UnrealArch.Arm64), true, false, null);
		string? previousTranslation = Environment.GetEnvironmentVariable(VCToolChain.PgoPathTranslationVariable);
		try
		{
			Environment.SetEnvironmentVariable(VCToolChain.PgoPathTranslationVariable, processTranslation);

			BuildMode.RestoreEnvironmentVariables([Tuple.Create(VCToolChain.PgoPathTranslationVariable, savedTranslation)]);

			List<string> expected = [.. processTranslation.Split(';').Union(savedTranslation.Split(';'))];
			CollectionAssert.AreEquivalent(expected, Environment.GetEnvironmentVariable(VCToolChain.PgoPathTranslationVariable)?.Split(';'));
		}
		finally
		{
			Environment.SetEnvironmentVariable(VCToolChain.PgoPathTranslationVariable, previousTranslation);
		}
	}

	/// <summary>
	/// Creates the TestStub game target with its project in a test directory, and its host platform rules for project generation with bUseVFS
	/// </summary>
	/// <param name="testDirectory">The test directory</param>
	/// <param name="defaultEngineIni">Contents of the DefaultEngine.ini of the project, or null for none</param>
	/// <returns>The rules</returns>
	private static TargetRules CreateGenerationRules(SafeTestDirectory testDirectory, string? defaultEngineIni = null)
	{
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference sourceDirectory = DirectoryReference.Combine(rootDirectory, "Source");
		DirectoryReference.CreateDirectory(sourceDirectory);
		FileReference.Copy(FileReference.Combine(TestDirs.Stubs, "TargetStubs", $"{TargetName}.Target.ubttest"), FileReference.Combine(sourceDirectory, $"{TargetName}.Target.cs"));
		FileReference projectFile = FileReference.Combine(rootDirectory, $"{TargetName}_{Guid.NewGuid():N}.uproject");
		FileReference.Copy(FileReference.Combine(TestDirs.Stubs, "UprojectStubs", $"{TargetName}.uproject.ubttest"), projectFile);
		if (defaultEngineIni != null)
		{
			DirectoryReference configDirectory = DirectoryReference.Combine(rootDirectory, "Config");
			DirectoryReference.CreateDirectory(configDirectory);
			FileReference.WriteAllText(FileReference.Combine(configDirectory, "DefaultEngine.ini"), defaultEngineIni);
		}

		TargetRules generationRules = CreateRules(projectFile, BuildHostPlatform.Current.Platform, UnrealIntermediateEnvironment.GenerateProjectFiles);
		generationRules.bUseVFS = true;
		return generationRules;
	}

	/// <summary>
	/// Creates the Development rules of TestStub for a platform and an intermediate environment
	/// </summary>
	/// <param name="projectFile">The project file of TestStub</param>
	/// <param name="platform">The platform</param>
	/// <param name="intermediateEnvironment">The intermediate environment</param>
	/// <param name="architectures">The architectures, or null for the active architectures of the platform</param>
	/// <returns>The rules</returns>
	private static TargetRules CreateRules(FileReference? projectFile, UnrealTargetPlatform platform, UnrealIntermediateEnvironment intermediateEnvironment, UnrealArchitectures? architectures = null)
	{
		TestLogger logger = new();
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(projectFile, TargetName, false, false, false, null, false, logger);
		return rulesAssembly.CreateTargetRules(TargetName, platform, UnrealTargetConfiguration.Development, architectures, projectFile, null, logger, false, TargetRulesValidationOptions.ValidateNothing, intermediateEnvironment);
	}

	/// <summary>
	/// Gets the root folders that SetUpGlobalEnvironment sets for a build of TestStub with its project, merged as for a module under the project
	/// </summary>
	/// <param name="projectFile">The project file of TestStub</param>
	/// <param name="platform">The platform of the build</param>
	/// <param name="architectures">The architectures of the build, or null for the active architectures of the platform</param>
	/// <returns>The virtual and the local directory of each root folder, in CppRootPaths order</returns>
	private static List<(DirectoryReference Vfs, DirectoryReference Local)> GetGlobalRootFolders(FileReference? projectFile, UnrealTargetPlatform platform, UnrealArchitectures? architectures = null)
	{
		TargetRules buildRules = CreateRules(projectFile, platform, UnrealIntermediateEnvironment.Default, architectures);
		CppCompileEnvironment compileEnvironment = new(platform, CppConfiguration.Development, buildRules.Architectures, SourceFileMetadataCache.CreateHierarchy(null, new TestLogger()));
		LinkEnvironment linkEnvironment = new(platform, CppConfiguration.Development, buildRules.Architectures);
		new TestToolChain(new TestLogger()).SetUpGlobalEnvironment(new ReadOnlyTargetRules(buildRules), compileEnvironment, linkEnvironment);

		CppRootPaths rootPaths = new(compileEnvironment.RootPaths);
		rootPaths.Merge(compileEnvironment.ProjectRootPaths);
		return [.. rootPaths.Select(x => (x.vfs, x.local))];
	}

	/// <summary>
	/// Gets the PGO path translation of a Win64 build of TestStub with its project
	/// </summary>
	/// <param name="projectFile">The project file of TestStub</param>
	/// <param name="architectures">The architectures of the build, or null for the active architectures of Win64</param>
	/// <param name="pgoProfile">Whether the build is a PGO profile build</param>
	/// <param name="pgoOptimize">Whether the build is a PGO optimize build</param>
	/// <param name="inheritedTranslation">The PGO_PATH_TRANSLATION value to add to, or null for none</param>
	/// <returns>The translation</returns>
	private static string GetPgoPathTranslation(FileReference? projectFile, UnrealArchitectures? architectures, bool pgoProfile, bool pgoOptimize, string? inheritedTranslation)
	{
		TargetRules buildRules = CreateRules(projectFile, UnrealTargetPlatform.Win64, UnrealIntermediateEnvironment.Default, architectures);
		buildRules.bPGOProfile = pgoProfile;
		buildRules.bPGOOptimize = pgoOptimize;
		return VCToolChain.GetPgoPathTranslation(new ReadOnlyTargetRules(buildRules), inheritedTranslation);
	}

	/// <summary>
	/// Gets the PGO path translations that map the local and the virtual directory of a root folder to the upper case name of the virtual directory
	/// </summary>
	/// <param name="rootFolder">The virtual and the local directory of the root folder</param>
	/// <returns>The translations, each in the form path=name</returns>
	private static string[] GetPgoPathTranslations((DirectoryReference Vfs, DirectoryReference Local) rootFolder)
	{
		string name = rootFolder.Vfs.GetDirectoryName().ToUpperInvariant();
		return [$"{rootFolder.Local}={name}", $"{rootFolder.Vfs}={name}"];
	}

	/// <summary>
	/// Gets the virtual and the local directory of an LLDB source map command
	/// </summary>
	/// <param name="sourceMapping">The command, with both directories in quotes</param>
	/// <returns>The virtual and the local directory</returns>
	private static (DirectoryReference Vfs, DirectoryReference Local) ParseSourceMapping(string sourceMapping)
	{
		string[] parts = sourceMapping.Split('"');
		return (new DirectoryReference(parts[1]), new DirectoryReference(parts[3]));
	}
}
