// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the target rules, executable path and build command of one combination
/// </summary>
[TestClass]
public class CombinationFactsTests
{
	/// <summary>
	/// Compiles the rules assembly of the editor target stub, whose files stay until the class cleanup
	/// </summary>
	/// <param name="context">The test context</param>
	[ClassInitialize]
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Required for UnitTesting")]
	public static void CreateRulesAssembly(TestContext context)
	{
		s_testRootDirectory = TestDirs.Create();
		s_testSourceDirectory = SafeTestDirectory.CreateTestDirectory(DirectoryReference.Combine(new DirectoryReference(s_testRootDirectory.TemporaryDirectory), "Source").FullName);
		s_testTargetFile = new(FileReference.ReadAllText(FileReference.Combine(TestDirs.Stubs, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", s_testSourceDirectory.TemporaryDirectory);
		s_testUprojectFile = TestDirs.CreateUniqueUproject(s_testRootDirectory.TemporaryDirectory);

		s_uproject = new(s_testUprojectFile.TemporaryFile);
		s_rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(s_uproject, "TestStubEditor", false, false, false, null, false, new TestLogger());
	}

	/// <summary>
	/// Deletes the files of the editor target stub
	/// </summary>
	[ClassCleanup]
	public static void DeleteStubFiles()
	{
		s_testUprojectFile?.Dispose();
		s_testTargetFile?.Dispose();
		s_testSourceDirectory?.Dispose();
		s_testRootDirectory?.Dispose();
	}

	/// <summary>
	/// Checks that a shared modular game on Win64 is UnrealGame for the Visual Studio and Visual Studio Code policies and the target name for the Xcode policies
	/// </summary>
	[TestMethod]
	public void SharedModularGameOnWin64IsUnrealGameForVCProjectAndVSCodeAndTargetNameForXcodeAndXcodeLegacy()
	{
		ProjectTarget target = CreateTarget("SharedGame", CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared));

		string sharedName = UEBuildTarget.GetAppNameForTargetType(TargetType.Game);
		Assert.AreEqual(sharedName, GetExecutable(target, ExecutablePathPolicy.VCProject).BaseName);
		Assert.AreEqual(sharedName, GetExecutable(target, ExecutablePathPolicy.VSCode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).BaseName);
	}

	/// <summary>
	/// Checks that shared modular client, server and editor targets on Win64 are UnrealClient, UnrealServer and UnrealEditor for every policy
	/// </summary>
	[TestMethod]
	public void SharedModularClientServerAndEditorOnWin64AreUnrealClientUnrealServerAndUnrealEditorForEveryPolicy()
	{
		foreach (TargetType targetType in (TargetType[])[TargetType.Client, TargetType.Server, TargetType.Editor])
		{
			ProjectTarget target = CreateTarget($"Shared{targetType}", CreateRules(targetType, TargetLinkType.Modular, TargetBuildEnvironment.Shared));
			foreach (ExecutablePathPolicy policy in s_policies)
			{
				Assert.AreEqual(UEBuildTarget.GetAppNameForTargetType(targetType), GetExecutable(target, policy).BaseName, $"{targetType} with {GetPolicyName(policy)}");
			}
		}
	}

	/// <summary>
	/// Checks that a shared modular program on Win64 keeps its rules name for the Visual Studio policy and its target name for the other policies
	/// </summary>
	[TestMethod]
	public void SharedModularProgramOnWin64KeepsRulesNameForVCProjectAndTargetNameForOtherPolicies()
	{
		TargetRules rules = CreateRules(TargetType.Program, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		ProjectTarget target = CreateTarget("SharedProgram", rules);

		Assert.AreEqual(rules.Name, GetExecutable(target, ExecutablePathPolicy.VCProject).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.VSCode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).BaseName);
	}

	/// <summary>
	/// Checks that a monolithic shared game is UnrealGame for the Visual Studio Code policy only, on Win64 by its link type and on Android by the platform
	/// </summary>
	[TestMethod]
	public void MonolithicSharedGameIsUnrealGameForVSCodeOnlyOnWin64ByLinkTypeAndOnAndroidByPlatform()
	{
		TargetRules monolithicRules = CreateRules(TargetType.Game, TargetLinkType.Monolithic, TargetBuildEnvironment.Shared);
		TargetRules modularRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		Assert.IsTrue(UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Android).ShouldCompileMonolithicBinary(UnrealTargetPlatform.Android));

		AssertSharedNameForVSCodeOnly(CreateTarget("MonolithicGame", monolithicRules), monolithicRules, UnrealTargetPlatform.Win64);
		AssertSharedNameForVSCodeOnly(CreateTarget("ModularGame", modularRules), modularRules, UnrealTargetPlatform.Android);
	}

	/// <summary>
	/// Checks that a unique modular game under its .uproject directory has the output directory under the .uproject directory, or the .uproject directory for Visual Studio Code
	/// </summary>
	[TestMethod]
	public void UniqueModularGameUnderUprojectDirectoryHasUprojectOutputDirectoryForEveryPolicy()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		ProjectTarget target = CreateTarget("UniqueGame", rules, Uproject);
		FileReference rulesFile = GetRulesFile(rules);
		Assert.IsTrue(rulesFile.IsUnderDirectory(Uproject.Directory));

		DirectoryReference outputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Uproject.Directory, rulesFile);
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.VCProject).RootDirectory);
		Assert.AreEqual(Uproject.Directory, GetExecutable(target, ExecutablePathPolicy.VSCode).RootDirectory);
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.Xcode).RootDirectory);
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).RootDirectory);
	}

	/// <summary>
	/// Checks that a shared modular program with a .uproject has the output directory under the engine directory for the Visual Studio and Xcode policies and the .uproject directory for Visual Studio Code
	/// </summary>
	[TestMethod]
	public void SharedModularProgramWithUprojectHasEngineOutputDirectoryForVCProjectXcodeAndXcodeLegacyAndUprojectDirectoryForVSCode()
	{
		TargetRules rules = CreateRules(TargetType.Program, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		ProjectTarget target = CreateTarget("ProgramWithUproject", rules, Uproject);

		DirectoryReference outputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, GetRulesFile(rules));
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.VCProject).RootDirectory);
		Assert.AreEqual(Uproject.Directory, GetExecutable(target, ExecutablePathPolicy.VSCode).RootDirectory);
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.Xcode).RootDirectory);
		Assert.AreEqual(outputDirectory, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).RootDirectory);
	}

	/// <summary>
	/// Checks that a rules name different from the target name of a unique modular game is the base name for the Visual Studio policy only
	/// </summary>
	[TestMethod]
	public void RulesNameDifferentFromTargetNameOfUniqueModularGameIsUsedByVCProjectOnly()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		rules.Name = "RenamedGame";
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		Assert.AreNotEqual(target.Name, rules.Name);

		Assert.AreEqual(rules.Name, GetExecutable(target, ExecutablePathPolicy.VCProject).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.VSCode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).BaseName);
	}

	/// <summary>
	/// Checks that the name of the combination rules is the base name for the Visual Studio policy only
	/// </summary>
	[TestMethod]
	public void CombinationRulesNameIsUsedByVCProjectOnly()
	{
		TargetRules defaultRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		TargetRules combinationRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		combinationRules.Name = "CombinationGame";
		ProjectTarget target = CreateTarget("UniqueGame", defaultRules, (_, _) => combinationRules);

		Assert.AreEqual(combinationRules.Name, GetExecutable(target, ExecutablePathPolicy.VCProject).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.VSCode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode).BaseName);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).BaseName);
	}

	/// <summary>
	/// Checks that the output file of the combination rules is the file of the Visual Studio policy under its root directory, and that the Visual Studio Code policy ignores it
	/// </summary>
	[TestMethod]
	public void CombinationRulesOutputFileIsUsedByVCProjectOnly()
	{
		TargetRules defaultRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		TargetRules combinationRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		combinationRules.OutputFile = "CustomOutput.exe";
		ProjectTarget target = CreateTarget("UniqueGame", defaultRules, (_, _) => combinationRules);
		ProjectTarget targetWithoutOutputFile = CreateTarget("UniqueGame", defaultRules);

		CombinationExecutable executable = GetExecutable(target, ExecutablePathPolicy.VCProject);
		Assert.AreEqual(FileReference.Combine(executable.RootDirectory, combinationRules.OutputFile), executable.File);
		Assert.AreEqual(GetExecutable(targetWithoutOutputFile, ExecutablePathPolicy.VSCode).File, GetExecutable(target, ExecutablePathPolicy.VSCode).File);
	}

	/// <summary>
	/// Checks that the monolithic link type of the combination rules moves the root directory of every policy from the engine to the .uproject directory
	/// </summary>
	[TestMethod]
	public void CombinationRulesMonolithicLinkTypeMovesRootFromEngineToUprojectDirectoryForEveryPolicy()
	{
		TargetRules defaultRules = CreateRules(TargetType.Editor, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		TargetRules combinationRules = CreateRules(TargetType.Editor, TargetLinkType.Monolithic, TargetBuildEnvironment.Shared);
		ProjectTarget monolithicTarget = CreateTarget("Editor", defaultRules, (_, _) => combinationRules, Uproject);
		ProjectTarget modularTarget = CreateTarget("Editor", defaultRules, Uproject);
		FileReference rulesFile = GetRulesFile(defaultRules);

		foreach (ExecutablePathPolicy policy in s_policies)
		{
			DirectoryReference monolithicRoot = policy == ExecutablePathPolicy.VSCode ? Uproject.Directory : UEBuildTarget.GetOutputDirectoryForExecutable(Uproject.Directory, rulesFile);
			DirectoryReference modularRoot = policy == ExecutablePathPolicy.VSCode ? Unreal.EngineDirectory : UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, rulesFile);
			Assert.AreEqual(monolithicRoot, GetExecutable(monolithicTarget, policy).RootDirectory, GetPolicyName(policy));
			Assert.AreEqual(modularRoot, GetExecutable(modularTarget, policy).RootDirectory, GetPolicyName(policy));
		}
	}

	/// <summary>
	/// Checks that when the rules delegate throws a BuildException, the Visual Studio policy reads the default rules and the other policies take the monolithic answer of the platform
	/// </summary>
	[TestMethod]
	public void RulesDelegateThrowingBuildExceptionFallsBackToDefaultRulesForVCProjectAndToPlatformMonolithicForOtherPolicies()
	{
		TargetRules defaultRules = CreateRules(TargetType.Editor, TargetLinkType.Monolithic, TargetBuildEnvironment.Shared);
		ProjectTarget target = CreateTarget("Editor", defaultRules, (_, _) => throw new BuildException("No rules"), Uproject);
		FileReference rulesFile = GetRulesFile(defaultRules);
		DirectoryReference uprojectOutputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Uproject.Directory, rulesFile);
		DirectoryReference engineOutputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, rulesFile);
		string sharedName = UEBuildTarget.GetAppNameForTargetType(TargetType.Editor);

		Assert.IsNull(CombinationFacts.Create(new ProjectTargetMatrixEntry(UnrealTargetConfiguration.Development, UnrealTargetPlatform.Win64, target)).Rules);
		CombinationExecutable vcExecutable = GetExecutable(target, ExecutablePathPolicy.VCProject);
		Assert.AreEqual(uprojectOutputDirectory, vcExecutable.RootDirectory);
		Assert.AreEqual(defaultRules.Name, vcExecutable.BaseName);
		CombinationExecutable vsCodeExecutable = GetExecutable(target, ExecutablePathPolicy.VSCode);
		Assert.AreEqual(Unreal.EngineDirectory, vsCodeExecutable.RootDirectory);
		Assert.AreEqual(sharedName, vsCodeExecutable.BaseName);
		Assert.AreEqual(new CombinationExecutable(engineOutputDirectory, sharedName, null), GetExecutable(target, ExecutablePathPolicy.Xcode));
		Assert.AreEqual(new CombinationExecutable(engineOutputDirectory, sharedName, null), GetExecutable(target, ExecutablePathPolicy.XcodeLegacy));

		UnrealTargetPlatform android = UnrealTargetPlatform.Android;
		Assert.AreEqual(Uproject.Directory, GetExecutable(target, ExecutablePathPolicy.VSCode, android).RootDirectory);
		Assert.AreEqual(new CombinationExecutable(uprojectOutputDirectory, target.Name, null), GetExecutable(target, ExecutablePathPolicy.Xcode, android));
		Assert.AreEqual(new CombinationExecutable(uprojectOutputDirectory, target.Name, null), GetExecutable(target, ExecutablePathPolicy.XcodeLegacy, android));
	}

	/// <summary>
	/// Checks that an exception other than a BuildException from either rules delegate propagates from Create
	/// </summary>
	[TestMethod]
	public void RulesDelegateThrowingOtherExceptionPropagatesFromCreate()
	{
		DirectoryReference directory = DirectoryReference.GetCurrentDirectory();
		ProjectTarget target = new(FileReference.Combine(directory, "Game.Target.cs"), FileReference.Combine(directory, "Game.vcxproj"), null, CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared), s_platforms, (_, _) => throw new InvalidOperationException(), (_, _, _) => throw new InvalidOperationException());
		ProjectTargetMatrixEntry entry = new(UnrealTargetConfiguration.Development, UnrealTargetPlatform.Win64, target);

		Assert.ThrowsExactly<InvalidOperationException>(() => CombinationFacts.Create(entry));
		Assert.ThrowsExactly<InvalidOperationException>(() => CombinationFacts.Create(entry, UnrealArch.X64));
	}

	/// <summary>
	/// Checks that ExeBinariesSubFolder adds a folder to the file of the Visual Studio policy only
	/// </summary>
	[TestMethod]
	public void ExeBinariesSubFolderIsUsedByVCProjectOnly()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		TargetRules subFolderRules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		subFolderRules.ExeBinariesSubFolder = "SubFolder";
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		ProjectTarget subFolderTarget = CreateTarget("UniqueGame", subFolderRules);

		FileReference file = GetFile(target, ExecutablePathPolicy.VCProject);
		Assert.AreEqual(FileReference.Combine(DirectoryReference.Combine(file.Directory, subFolderRules.ExeBinariesSubFolder), file.GetFileName()), GetFile(subFolderTarget, ExecutablePathPolicy.VCProject));
		Assert.AreEqual(GetFile(target, ExecutablePathPolicy.VSCode), GetFile(subFolderTarget, ExecutablePathPolicy.VSCode));
	}

	/// <summary>
	/// Checks that the undecorated configuration has no suffix and every other configuration has the platform and configuration suffix for the Visual Studio and Visual Studio Code policies
	/// </summary>
	[TestMethod]
	public void UndecoratedConfigurationHasNoSuffixAndOtherConfigurationsHavePlatformAndConfigurationSuffixForVCProjectAndVSCode()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		UnrealTargetPlatform platform = UnrealTargetPlatform.Win64;
		string extension = UEBuildPlatform.GetBuildPlatform(platform).GetBinaryExtension(UEBuildBinaryType.Executable);

		foreach (UnrealTargetConfiguration configuration in s_configurations)
		{
			string suffix = configuration == rules.UndecoratedConfiguration ? "" : rules.DecoratedSeparator + platform + rules.DecoratedSeparator + configuration;
			Assert.AreEqual(rules.Name + suffix + extension, GetFile(target, ExecutablePathPolicy.VCProject, platform, configuration).GetFileName(), configuration.ToString());
			Assert.AreEqual(target.Name + suffix + extension, GetFile(target, ExecutablePathPolicy.VSCode, platform, configuration).GetFileName(), configuration.ToString());
		}
	}

	/// <summary>
	/// Checks that the combination architecture arm64 with the rules architecture x64 on Win64 adds the arm64 suffix for the Visual Studio policy only
	/// </summary>
	[TestMethod]
	public void Win64CombinationArchitectureArm64WithRulesArchitectureX64HasArm64SuffixForVCProjectOnly()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique, new UnrealArchitectures(UnrealArch.X64));
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		string extension = UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Win64).GetBinaryExtension(UEBuildBinaryType.Executable);

		Assert.AreEqual(rules.Name + UnrealArch.Arm64 + extension, GetFile(target, ExecutablePathPolicy.VCProject, architecture: UnrealArch.Arm64).GetFileName());
		Assert.AreEqual(target.Name + extension, GetFile(target, ExecutablePathPolicy.VSCode, architecture: UnrealArch.Arm64).GetFileName());
	}

	/// <summary>
	/// Checks that default and combination rules with the architecture arm64 on Win64 add the arm64 suffix for the Visual Studio and Visual Studio Code policies
	/// </summary>
	[TestMethod]
	public void DefaultAndCombinationRulesArchitectureArm64HaveArm64SuffixForVCProjectAndVSCode()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique, new UnrealArchitectures(UnrealArch.Arm64));
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		string extension = UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Win64).GetBinaryExtension(UEBuildBinaryType.Executable);

		Assert.AreEqual(rules.Name + UnrealArch.Arm64 + extension, GetFile(target, ExecutablePathPolicy.VCProject).GetFileName());
		Assert.AreEqual(target.Name + UnrealArch.Arm64 + extension, GetFile(target, ExecutablePathPolicy.VSCode).GetFileName());
	}

	/// <summary>
	/// Checks that the rules and combination architecture x64 on Win64 add no architecture suffix for the Visual Studio and Visual Studio Code policies
	/// </summary>
	[TestMethod]
	public void ArchitectureX64HasNoArchitectureSuffixForVCProjectAndVSCode()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique, new UnrealArchitectures(UnrealArch.X64));
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		string extension = UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.Win64).GetBinaryExtension(UEBuildBinaryType.Executable);

		Assert.AreEqual(rules.Name + extension, GetFile(target, ExecutablePathPolicy.VCProject, architecture: UnrealArch.X64).GetFileName());
		Assert.AreEqual(target.Name + extension, GetFile(target, ExecutablePathPolicy.VSCode, architecture: UnrealArch.X64).GetFileName());
	}

	/// <summary>
	/// Checks that a shared modular editor in an engine extension directory has the engine directory for every policy, its rules name for the Visual Studio policy, its target name for the Xcode policies, and the shared name for Visual Studio Code
	/// </summary>
	[TestMethod]
	public void SharedModularEditorInEngineExtensionDirectoryHasEngineDirectoryAndRulesNameForVCProjectTargetNameForXcodeAndXcodeLegacyAndUnrealEditorForVSCode()
	{
		DirectoryReference? extensionDirectory = Unreal.GetExtensionDirs(Unreal.EngineDirectory, includeBaseDirectory: false).FirstOrDefault();
		if (extensionDirectory == null)
		{
			Assert.Inconclusive("The engine has no extension directory");
		}
		FileReference targetFile = FileReference.Combine(extensionDirectory, "Source", "ExtensionEditor.Target.cs");
		TargetRules rules = CreateRules(TargetType.Editor, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		rules.File = targetFile;
		ProjectTarget target = new(targetFile, targetFile.ChangeExtension(".vcxproj"), null, rules, s_platforms, (_, _) => rules, (_, _, _) => rules);

		CombinationExecutable vcExecutable = GetExecutable(target, ExecutablePathPolicy.VCProject);
		Assert.IsTrue(vcExecutable.RootDirectory == Unreal.EngineDirectory, "VCProject root is not the engine directory");
		Assert.AreEqual(rules.Name, vcExecutable.BaseName);
		foreach (ExecutablePathPolicy policy in (ExecutablePathPolicy[])[ExecutablePathPolicy.Xcode, ExecutablePathPolicy.XcodeLegacy])
		{
			CombinationExecutable executable = GetExecutable(target, policy);
			Assert.IsTrue(executable.RootDirectory == Unreal.EngineDirectory, $"{GetPolicyName(policy)} root is not the engine directory");
			Assert.AreEqual(target.Name, executable.BaseName, GetPolicyName(policy));
		}
		CombinationExecutable vsCodeExecutable = GetExecutable(target, ExecutablePathPolicy.VSCode);
		Assert.IsTrue(vsCodeExecutable.RootDirectory == Unreal.EngineDirectory, "VSCode root is not the engine directory");
		Assert.AreEqual(UEBuildTarget.GetAppNameForTargetType(TargetType.Editor), vsCodeExecutable.BaseName);
	}

	/// <summary>
	/// Checks that bForceTargetNameAsExeName on the combination rules of a shared modular editor keeps the target name for the Xcode policy only
	/// </summary>
	[TestMethod]
	public void ForceTargetNameAsExeNameOnCombinationRulesOfSharedModularEditorKeepsTargetNameForXcodeOnly()
	{
		TargetRules defaultRules = CreateRules(TargetType.Editor, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		TargetRules combinationRules = CreateRules(TargetType.Editor, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		combinationRules.MacPlatform.bForceTargetNameAsExeName = true;
		ProjectTarget target = CreateTarget("SharedEditor", defaultRules, (_, _) => combinationRules);

		string sharedName = UEBuildTarget.GetAppNameForTargetType(TargetType.Editor);
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode).BaseName);
		Assert.AreEqual(sharedName, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy).BaseName);
		Assert.AreEqual(sharedName, GetExecutable(target, ExecutablePathPolicy.VCProject).BaseName);
		Assert.AreEqual(sharedName, GetExecutable(target, ExecutablePathPolicy.VSCode).BaseName);
	}

	/// <summary>
	/// Checks that the Xcode policies give a root directory and a base name and no file
	/// </summary>
	[TestMethod]
	public void XcodeAndXcodeLegacyGiveRootDirectoryAndBaseNameWithoutFile()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Unique);
		ProjectTarget target = CreateTarget("UniqueGame", rules);
		DirectoryReference outputDirectory = UEBuildTarget.GetOutputDirectoryForExecutable(Unreal.EngineDirectory, GetRulesFile(rules));

		Assert.AreEqual(new CombinationExecutable(outputDirectory, target.Name, null), GetExecutable(target, ExecutablePathPolicy.Xcode));
		Assert.AreEqual(new CombinationExecutable(outputDirectory, target.Name, null), GetExecutable(target, ExecutablePathPolicy.XcodeLegacy));
	}

	/// <summary>
	/// Checks that Create calls the rules delegate with the architecture once when an architecture is given, and the delegate without it once otherwise
	/// </summary>
	[TestMethod]
	public void CreateWithArchitectureCallsDelegateWithArchitectureOnceAndWithoutArchitectureCallsDelegateOnce()
	{
		TargetRules rules = CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared);
		int delegateCalls = 0;
		int delegateWithArchitectureCalls = 0;
		UnrealArch? createdArchitecture = null;
		DirectoryReference directory = DirectoryReference.GetCurrentDirectory();
		Func<UnrealTargetPlatform, UnrealTargetConfiguration, TargetRules> createRules = (_, _) =>
		{
			delegateCalls++;
			return rules;
		};
		Func<UnrealTargetPlatform, UnrealTargetConfiguration, UnrealArch, TargetRules> createRulesWithArchitecture = (_, _, architecture) =>
		{
			delegateWithArchitectureCalls++;
			createdArchitecture = architecture;
			return rules;
		};
		ProjectTarget target = new(FileReference.Combine(directory, "Game.Target.cs"), FileReference.Combine(directory, "Game.vcxproj"), null, rules, s_platforms, createRules, createRulesWithArchitecture);
		ProjectTargetMatrixEntry entry = new(UnrealTargetConfiguration.Development, UnrealTargetPlatform.Win64, target);

		CombinationFacts facts = CombinationFacts.Create(entry, UnrealArch.Arm64);
		Assert.AreEqual(0, delegateCalls);
		Assert.AreEqual(1, delegateWithArchitectureCalls);
		Assert.AreEqual<UnrealArch?>(UnrealArch.Arm64, createdArchitecture);
		Assert.AreEqual<UnrealArch?>(UnrealArch.Arm64, facts.Architecture);
		Assert.AreSame(rules, facts.Rules);

		facts = CombinationFacts.Create(entry);
		Assert.AreEqual(1, delegateCalls);
		Assert.AreEqual(1, delegateWithArchitectureCalls);
		Assert.IsNull(facts.Architecture);
		Assert.AreSame(rules, facts.Rules);
		Assert.AreEqual(entry, facts.Entry);
	}

	/// <summary>
	/// Checks that the build command of a Win64 DebugGame game with the architecture arm64 starts with the target, platform and configuration and passes -architecture=arm64
	/// </summary>
	[TestMethod]
	public void BuildCommandOfWin64DebugGameGameWithArm64StartsWithTargetWin64DebugGameAndHasArchitectureArm64()
	{
		ProjectTarget target = CreateTarget("Game", CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared));
		ProjectTargetMatrixEntry entry = new(UnrealTargetConfiguration.DebugGame, UnrealTargetPlatform.Win64, target);

		string arguments = CombinationFacts.Create(entry, UnrealArch.Arm64).CreateBuildCommandBuilder(VCProjectFileFormat.Default, "", null).GetBuildArguments();
		StringAssert.StartsWith(arguments, $"{target.Name} {entry.Platform} {entry.Configuration}", StringComparison.Ordinal);
		StringAssert.Contains(arguments, $" -architecture={UnrealArch.Arm64}", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that the build command of a combination without an architecture has no -architecture= argument
	/// </summary>
	[TestMethod]
	public void BuildCommandWithoutArchitectureHasNoArchitectureArgument()
	{
		ProjectTarget target = CreateTarget("Game", CreateRules(TargetType.Game, TargetLinkType.Modular, TargetBuildEnvironment.Shared));
		ProjectTargetMatrixEntry entry = new(UnrealTargetConfiguration.DebugGame, UnrealTargetPlatform.Win64, target);

		string arguments = CombinationFacts.Create(entry).CreateBuildCommandBuilder(VCProjectFileFormat.Default, "", null).GetBuildArguments();
		StringAssert.StartsWith(arguments, $"{target.Name} {entry.Platform} {entry.Configuration}", StringComparison.Ordinal);
		Assert.IsFalse(arguments.Contains("-architecture=", StringComparison.Ordinal), arguments);
	}

	/// <summary>
	/// Checks that the build command of an editor starts with -Target=, because the default builder also builds ShaderCompileWorker for an editor
	/// </summary>
	[TestMethod]
	public void BuildCommandOfEditorStartsWithTargetArgument()
	{
		if (Unreal.IsEngineInstalled())
		{
			Assert.Inconclusive("An installed engine builds no ShaderCompileWorker");
		}
		ProjectTarget target = CreateTarget("Editor", CreateRules(TargetType.Editor, TargetLinkType.Modular, TargetBuildEnvironment.Shared));
		ProjectTargetMatrixEntry entry = new(UnrealTargetConfiguration.Development, UnrealTargetPlatform.Win64, target);

		BuildCommandBuilder builder = CombinationFacts.Create(entry).CreateBuildCommandBuilder(VCProjectFileFormat.Default, "", null);
		Assert.IsTrue(builder.EditorDependsOnShaderCompileWorker);
		StringAssert.StartsWith(builder.GetBuildArguments(), $"-Target=\"{target.Name} {entry.Platform} {entry.Configuration}", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that a game is UnrealGame for the Visual Studio Code policy, the rules name for the Visual Studio policy and the target name for the Xcode policies
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="rules">The rules of the target</param>
	/// <param name="platform">The platform</param>
	private static void AssertSharedNameForVSCodeOnly(ProjectTarget target, TargetRules rules, UnrealTargetPlatform platform)
	{
		Assert.AreEqual(rules.Name, GetExecutable(target, ExecutablePathPolicy.VCProject, platform).BaseName, platform.ToString());
		Assert.AreEqual(UEBuildTarget.GetAppNameForTargetType(TargetType.Game), GetExecutable(target, ExecutablePathPolicy.VSCode, platform).BaseName, platform.ToString());
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.Xcode, platform).BaseName, platform.ToString());
		Assert.AreEqual(target.Name, GetExecutable(target, ExecutablePathPolicy.XcodeLegacy, platform).BaseName, platform.ToString());
	}

	/// <summary>
	/// Creates Win64 rules of the editor target stub with a target type, link type and build environment
	/// </summary>
	/// <param name="targetType">The target type</param>
	/// <param name="linkType">The link type</param>
	/// <param name="buildEnvironment">The build environment</param>
	/// <param name="architectures">The architectures, or null for the default of the platform</param>
	/// <returns>The rules</returns>
	private static TargetRules CreateRules(TargetType targetType, TargetLinkType linkType, TargetBuildEnvironment buildEnvironment, UnrealArchitectures? architectures = null)
	{
		RulesAssembly rulesAssembly = s_rulesAssembly ?? throw new InvalidOperationException("The rules assembly is not compiled");
		TargetRules rules = rulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, architectures, Uproject, null, new TestLogger(), validationOptions: TargetRulesValidationOptions.ValidateNothing);
		rules.Type = targetType;
		rules.LinkType = linkType;
		rules.BuildEnvironment = buildEnvironment;
		return rules;
	}

	/// <summary>
	/// Creates a target whose rules delegates return its default rules
	/// </summary>
	/// <param name="name">The name of the target</param>
	/// <param name="rules">The default rules</param>
	/// <param name="uproject">The .uproject file, or null for none</param>
	/// <returns>The target</returns>
	private static ProjectTarget CreateTarget(string name, TargetRules rules, FileReference? uproject = null)
	{
		return CreateTarget(name, rules, (_, _) => rules, uproject);
	}

	/// <summary>
	/// Creates a target whose rules delegates call a function for the platform and configuration
	/// </summary>
	/// <param name="name">The name of the target</param>
	/// <param name="rules">The default rules</param>
	/// <param name="createRules">Creates the combination rules</param>
	/// <param name="uproject">The .uproject file, or null for none</param>
	/// <returns>The target</returns>
	private static ProjectTarget CreateTarget(string name, TargetRules rules, Func<UnrealTargetPlatform, UnrealTargetConfiguration, TargetRules> createRules, FileReference? uproject = null)
	{
		DirectoryReference directory = DirectoryReference.GetCurrentDirectory();
		return new ProjectTarget(FileReference.Combine(directory, $"{name}.Target.cs"), FileReference.Combine(directory, $"{name}.vcxproj"), uproject, rules, s_platforms, createRules, (platform, configuration, _) => createRules(platform, configuration));
	}

	/// <summary>
	/// Gets the executable of a target for one platform, configuration and architecture
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="policy">The policy</param>
	/// <param name="platform">The platform</param>
	/// <param name="configuration">The configuration</param>
	/// <param name="architecture">The architecture of the combination, or null for none</param>
	/// <returns>The executable</returns>
	private static CombinationExecutable GetExecutable(ProjectTarget target, ExecutablePathPolicy policy, UnrealTargetPlatform? platform = null, UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Development, UnrealArch? architecture = null)
	{
		ProjectTargetMatrixEntry entry = new(configuration, platform ?? UnrealTargetPlatform.Win64, target);
		return CombinationFacts.Create(entry, architecture).GetExecutable(policy);
	}

	/// <summary>
	/// Gets the executable file of a target for one platform, configuration and architecture
	/// </summary>
	/// <param name="target">The target</param>
	/// <param name="policy">The policy, which must make a file</param>
	/// <param name="platform">The platform</param>
	/// <param name="configuration">The configuration</param>
	/// <param name="architecture">The architecture of the combination, or null for none</param>
	/// <returns>The file</returns>
	private static FileReference GetFile(ProjectTarget target, ExecutablePathPolicy policy, UnrealTargetPlatform? platform = null, UnrealTargetConfiguration configuration = UnrealTargetConfiguration.Development, UnrealArch? architecture = null)
	{
		return GetExecutable(target, policy, platform, configuration, architecture).File ?? throw new AssertFailedException($"{GetPolicyName(policy)} made no file");
	}

	/// <summary>
	/// Gets the target file of rules
	/// </summary>
	/// <param name="rules">The rules</param>
	/// <returns>The file</returns>
	private static FileReference GetRulesFile(TargetRules rules)
	{
		return rules.File ?? throw new AssertFailedException("The rules have no file");
	}

	/// <summary>
	/// Gets the name of a policy for messages
	/// </summary>
	/// <param name="policy">The policy</param>
	/// <returns>The name of its static property</returns>
	private static string GetPolicyName(ExecutablePathPolicy policy)
	{
		return s_policyNames.First(entry => entry.Policy == policy).Name;
	}

	private static FileReference Uproject => s_uproject ?? throw new InvalidOperationException("The .uproject file is not created");

	private static readonly (ExecutablePathPolicy Policy, string Name)[] s_policyNames =
	[
		(ExecutablePathPolicy.VCProject, nameof(ExecutablePathPolicy.VCProject)),
		(ExecutablePathPolicy.VSCode, nameof(ExecutablePathPolicy.VSCode)),
		(ExecutablePathPolicy.Xcode, nameof(ExecutablePathPolicy.Xcode)),
		(ExecutablePathPolicy.XcodeLegacy, nameof(ExecutablePathPolicy.XcodeLegacy)),
	];

	private static readonly ExecutablePathPolicy[] s_policies = [.. s_policyNames.Select(entry => entry.Policy)];

	private static readonly UnrealTargetPlatform[] s_platforms = [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Android];

	private static readonly UnrealTargetConfiguration[] s_configurations = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown)];

	private static SafeTestDirectory? s_testRootDirectory;
	private static SafeTestDirectory? s_testSourceDirectory;
	private static SafeTestFile? s_testTargetFile;
	private static SafeTestFile? s_testUprojectFile;
	private static FileReference? s_uproject;
	private static RulesAssembly? s_rulesAssembly;
}
