// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the configuration that a target builds a module in, and the optimization that the module and its shared PCH get from it
/// </summary>
[TestClass]
public class ModuleConfigurationTests
{
	private const string Alpha = "Alpha";

	/// <summary>
	/// Checks that DebugGame builds a module that is not an engine module, cannot build DebugGame and is not the launch module, as a program module is, in Development with optimization
	/// </summary>
	[TestMethod]
	public void DebugGameBuildsAlphaInDevelopmentAndOptimizesItAndItsSharedPchWhenAlphaCannotBuildDebugGameAndIsNotTheLaunchModule()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateTarget(testRootDirectory, UnrealTargetConfiguration.DebugGame, false, out _);
		UEBuildModuleCPP alpha = GetAlpha(target);

		Assert.AreEqual(UnrealTargetConfiguration.Development, UEBuildTarget.GetModuleConfiguration(target.Rules, alpha.Rules));
		Assert.IsTrue(CreateModuleCompileEnvironment(target, alpha).OptimizeCode);
		Assert.IsTrue(alpha.CreateSharedPCHCompileEnvironment(target, TestStubTargets.CreateGlobalCompileEnvironment()).OptimizeCode);
	}

	/// <summary>
	/// Checks that DebugGame builds the launch module in DebugGame without optimization when it is not an engine module and cannot build DebugGame
	/// </summary>
	[TestMethod]
	public void DebugGameBuildsAlphaInDebugGameAndDoesNotOptimizeItOrItsSharedPchWhenAlphaCannotBuildDebugGameAndIsTheLaunchModule()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateTarget(testRootDirectory, UnrealTargetConfiguration.DebugGame, false, out TargetRules targetRules);
		targetRules.LaunchModuleName = Alpha;
		UEBuildModuleCPP alpha = GetAlpha(target);

		Assert.AreEqual(UnrealTargetConfiguration.DebugGame, UEBuildTarget.GetModuleConfiguration(target.Rules, alpha.Rules));
		Assert.IsFalse(CreateModuleCompileEnvironment(target, alpha).OptimizeCode);
		Assert.IsFalse(alpha.CreateSharedPCHCompileEnvironment(target, TestStubTargets.CreateGlobalCompileEnvironment()).OptimizeCode);
	}

	/// <summary>
	/// Checks that DebugGame builds a module that is not an engine module and can build DebugGame, as a project module is, in DebugGame without optimization
	/// </summary>
	[TestMethod]
	public void DebugGameBuildsAlphaInDebugGameAndDoesNotOptimizeItOrItsSharedPchWhenAlphaCanBuildDebugGame()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		UEBuildTarget target = CreateTarget(testRootDirectory, UnrealTargetConfiguration.DebugGame, true, out _);
		UEBuildModuleCPP alpha = GetAlpha(target);

		Assert.AreEqual(UnrealTargetConfiguration.DebugGame, UEBuildTarget.GetModuleConfiguration(target.Rules, alpha.Rules));
		Assert.IsFalse(CreateModuleCompileEnvironment(target, alpha).OptimizeCode);
		Assert.IsFalse(alpha.CreateSharedPCHCompileEnvironment(target, TestStubTargets.CreateGlobalCompileEnvironment()).OptimizeCode);
	}

	/// <summary>
	/// Checks that the other configurations build a module that is not an engine module and cannot build DebugGame in the target configuration, with the optimization of that configuration
	/// </summary>
	[TestMethod]
	public void DebugDevelopmentTestAndShippingBuildAlphaInTheTargetConfigurationAndOptimizeItAsThatConfigurationWhenAlphaCannotBuildDebugGame()
	{
		UnrealTargetConfiguration[] configurations = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(x => x != UnrealTargetConfiguration.Unknown && x != UnrealTargetConfiguration.DebugGame)];
		UnrealTargetConfiguration[] namedConfigurations = [UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.Development, UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping];
		CollectionAssert.AreEqual(namedConfigurations, configurations);

		foreach (UnrealTargetConfiguration configuration in configurations)
		{
			using SafeTestDirectory testRootDirectory = TestDirs.Create();
			UEBuildTarget target = CreateTarget(testRootDirectory, configuration, false, out _);
			UEBuildModuleCPP alpha = GetAlpha(target);
			bool expectedOptimizeCode = UEBuildModuleCPP.ShouldEnableOptimization(alpha.Rules.OptimizeCode, configuration, alpha.Rules.bTreatAsEngineModule, false);

			Assert.AreEqual(configuration, UEBuildTarget.GetModuleConfiguration(target.Rules, alpha.Rules));
			Assert.AreEqual(expectedOptimizeCode, CreateModuleCompileEnvironment(target, alpha).OptimizeCode, configuration.ToString());
		}
	}

	/// <summary>
	/// Creates a target with the module Alpha, which is not an engine module
	/// </summary>
	/// <param name="testRootDirectory">Directory for the project and its intermediates</param>
	/// <param name="configuration">Configuration of the target</param>
	/// <param name="alphaCanBuildDebugGame">Whether the rules context of Alpha can build DebugGame</param>
	/// <param name="targetRules">Receives the rules of the target</param>
	/// <returns>The target</returns>
	private static UEBuildTarget CreateTarget(SafeTestDirectory testRootDirectory, UnrealTargetConfiguration configuration, bool alphaCanBuildDebugGame, out TargetRules targetRules)
	{
		UEBuildTarget target = TestStubTargets.CreateStubTarget(new DirectoryReference(testRootDirectory.TemporaryDirectory), [(UEBuildBinaryType.DynamicLinkLibrary, [Alpha])], out targetRules, null, configuration);
		ModuleRules alphaRules = GetAlpha(target).Rules;
		alphaRules.bTreatAsEngineModule = false;
		alphaRules.Context = new ModuleRulesContext(alphaRules.Context) { CanBuildDebugGame = alphaCanBuildDebugGame };
		return target;
	}

	/// <summary>
	/// Gets the module Alpha of a target
	/// </summary>
	/// <param name="target">Target from CreateTarget</param>
	/// <returns>The module</returns>
	private static UEBuildModuleCPP GetAlpha(UEBuildTarget target)
	{
		return target.Binaries[0].Modules.OfType<UEBuildModuleCPP>().Single(x => x.Name == Alpha);
	}

	/// <summary>
	/// Creates the compile environment of a module in the first binary of a target
	/// </summary>
	/// <param name="target">Target from CreateTarget</param>
	/// <param name="module">Module of the first binary</param>
	/// <returns>The compile environment</returns>
	private static CppCompileEnvironment CreateModuleCompileEnvironment(UEBuildTarget target, UEBuildModuleCPP module)
	{
		return module.CreateModuleCompileEnvironment(target.Rules, target.Binaries[0].CreateBinaryCompileEnvironment(TestStubTargets.CreateGlobalCompileEnvironment()), new TestLogger());
	}
}
