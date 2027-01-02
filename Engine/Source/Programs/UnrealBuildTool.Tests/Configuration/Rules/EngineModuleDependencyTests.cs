// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests.Configuration.Rules;

/// <summary>
/// Tests the dependencies of the engine's own modules in a target that compiles against Engine.
/// A target without Engine cannot see a dependency that module rules only add when Target.bCompileAgainstEngine is set.
/// </summary>
[TestClass]
public class EngineModuleDependencyTests
{
	/// <summary>
	/// Names of the modules that the tested modules must not build: Engine, and a module that depends on it and has interfaces that RHIs use
	/// </summary>
	private static readonly string[] s_forbiddenModuleNames = ["Engine", "HeadMountedDisplay"];

	/// <summary>
	/// Name suffixes of the modules that describe a target platform and its devices to the editor and the cooker, for all platforms
	/// </summary>
	private static readonly string[] s_targetPlatformSuffixes = ["TargetPlatform", "TargetPlatformSettings", "DeviceDetection", "DeviceManagement"];

	/// <summary>
	/// Puts Win64 in the platform groups that module rules check. UnrealBuildTool does this when it registers its platforms, which tests do not do.
	/// </summary>
	/// <param name="context">The test context</param>
	[ClassInitialize]
	public static void RegisterPlatformGroups(TestContext context)
	{
		foreach (UnrealPlatformGroup group in (UnrealPlatformGroup[])[UnrealPlatformGroup.Windows, UnrealPlatformGroup.Microsoft, UnrealPlatformGroup.Desktop])
		{
			if (!UnrealTargetPlatform.Win64.IsInGroup(group))
			{
				UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Win64, group);
			}
		}
	}

	/// <summary>
	/// Checks that the rules of the desktop RHI modules do not depend on Engine in UnrealEditor Win64 Development
	/// </summary>
	[TestMethod]
	public void RHIModulesDoNotDependOnEngine()
	{
		AssertNoEngineDependencies((name, _) => name is "D3D11RHI" or "D3D12RHI" or "VulkanRHI", "D3D12RHI");
	}

	/// <summary>
	/// Checks that the rules of the target platform modules of all synced platforms do not depend on Engine in UnrealEditor Win64 Development
	/// </summary>
	[TestMethod]
	public void TargetPlatformModulesDoNotDependOnEngine()
	{
		AssertNoEngineDependencies((name, _) => s_targetPlatformSuffixes.Any(x => name.EndsWith(x, StringComparison.Ordinal)), "WindowsTargetPlatformSettings");
	}

	/// <summary>
	/// Checks that the rules of the target platform controls modules in Engine/Source do not depend on Engine in UnrealEditor Win64 Development.
	/// The ones in Engine/Platforms are left out, because not all of them can do without Engine yet.
	/// </summary>
	[TestMethod]
	public void TargetPlatformControlsModulesInEngineSourceDoNotDependOnEngine()
	{
		AssertNoEngineDependencies((name, file) => name.EndsWith("TargetPlatformControls", StringComparison.Ordinal) && file.IsUnderDirectory(Unreal.EngineSourceDirectory), "WindowsTargetPlatformControls");
	}

	/// <summary>
	/// Asserts that the rules of engine modules do not depend on Engine in UnrealEditor Win64 Development, and lists the dependencies if they do
	/// </summary>
	/// <param name="filter">Returns whether to check the module with a name and a rules file</param>
	/// <param name="expectedModuleName">Name of a module that the filter must find</param>
	private static void AssertNoEngineDependencies(Func<string, FileReference, bool> filter, string expectedModuleName)
	{
		ILogger logger = new TestLogger();
		RulesAssembly rulesAssembly = RulesCompiler.CreateEngineRulesAssembly(false, false, false, logger);
		ReadOnlyTargetRules target = new(rulesAssembly.CreateTargetRules("UnrealEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, new UnrealArchitectures(UnrealArch.X64), null, null, logger));
		Assert.IsTrue(target.bCompileAgainstEngine);
		List<string> allModuleNames = [];
		rulesAssembly.GetAllModuleNames(allModuleNames);
		string[] moduleNames = [.. allModuleNames.Where(x => rulesAssembly.GetModuleFileName(x) is FileReference file && filter(x, file)).Distinct().Order(StringComparer.Ordinal)];
		CollectionAssert.Contains(moduleNames, expectedModuleName);

		string[] dependencies = [.. moduleNames.SelectMany(x => GetEngineDependencies(rulesAssembly.CreateModuleRules(x, target, [], logger)).Select(y => $"{x} -> {y}"))];

		Assert.AreEqual(0, dependencies.Length, String.Join(Environment.NewLine, dependencies));
	}

	/// <summary>
	/// Gets the forbidden modules that module rules depend on. Modules that are only loaded dynamically count, because they are built too.
	/// The include paths of Engine count as well, because its headers need its generated code.
	/// </summary>
	/// <param name="rules">The module rules</param>
	/// <returns>The names of the modules, or an empty sequence when there are none</returns>
	private static IEnumerable<string> GetEngineDependencies(ModuleRules rules)
	{
		IEnumerable<string> builtModuleNames = rules.PublicDependencyModuleNames.Concat(rules.PrivateDependencyModuleNames).Concat(rules.DynamicallyLoadedModuleNames);
		IEnumerable<string> includedModuleNames = rules.PublicIncludePathModuleNames.Concat(rules.PrivateIncludePathModuleNames);
		return builtModuleNames.Intersect(s_forbiddenModuleNames, StringComparer.OrdinalIgnoreCase)
			.Union(includedModuleNames.Where(x => x.Equals("Engine", StringComparison.OrdinalIgnoreCase)), StringComparer.OrdinalIgnoreCase);
	}
}
