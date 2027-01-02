// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the generator policies of the project target matrix and its platform and configuration check
/// </summary>
[TestClass]
public class ProjectTargetMatrixTests
{
	/// <summary>
	/// Creates target rules of every target type from the editor target stub
	/// </summary>
	/// <param name="context">The test context</param>
	[ClassInitialize]
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Required for UnitTesting")]
	public static void CreateTargetRules(TestContext context)
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(DirectoryReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), "Source").FullName);
		using SafeTestFile testTargetFile = new(FileReference.ReadAllText(FileReference.Combine(TestDirs.Stubs, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile testUprojectFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);

		FileReference testUproject = new(testUprojectFile.TemporaryFile);
		RulesAssembly rulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubEditor", false, false, false, null, false, new TestLogger());
		foreach (TargetType targetType in Enum.GetValues<TargetType>())
		{
			TargetRules rules = rulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());
			rules.Type = targetType;
			s_targetRules[targetType] = rules;
		}
	}

	/// <summary>
	/// Saves the current project file generator, which the tests of the configuration arguments change
	/// </summary>
	[TestInitialize]
	public void SaveCurrentGenerator()
	{
		_currentGenerator = ProjectFileGenerator.Current;
	}

	/// <summary>
	/// Restores the current project file generator
	/// </summary>
	[TestCleanup]
	public void RestoreCurrentGenerator()
	{
		ProjectFileGenerator.Current = _currentGenerator;
	}

	/// <summary>
	/// Checks that the Rider policy visits the platforms first, then the configurations, then the targets
	/// </summary>
	[TestMethod]
	public void RiderPolicyVisitsPlatformThenConfigurationThenTarget()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		ProjectTarget[] targets = [CreateTarget("GameA", TargetType.Game, platforms), CreateTarget("GameB", TargetType.Game, platforms)];

		ProjectTargetMatrixEntry[] expected = [.. platforms.SelectMany(platform => s_configurations.SelectMany(configuration => targets.Select(target => new ProjectTargetMatrixEntry(configuration, platform, target))))];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.Rider([]), platforms, targets));
	}

	/// <summary>
	/// Checks that the Visual Studio workspace policy visits the configurations first, then the platforms, then the targets
	/// </summary>
	[TestMethod]
	public void VSWorkspacePolicyVisitsConfigurationThenPlatformThenTarget()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		ProjectTarget[] targets = [CreateTarget("GameA", TargetType.Game, platforms), CreateTarget("GameB", TargetType.Game, platforms)];

		ProjectTargetMatrixEntry[] expected = [.. s_configurations.SelectMany(configuration => platforms.SelectMany(platform => targets.Select(target => new ProjectTargetMatrixEntry(configuration, platform, target))))];
		CollectionAssert.AreEqual(expected, Enumerate(CreateVSWorkspacePolicy([]), platforms, targets));
	}

	/// <summary>
	/// Checks that the Rider and Visual Studio workspace policies include a program target only on the host platform in Debug and Development
	/// </summary>
	[TestMethod]
	public void ProgramTargetIsIncludedOnlyOnHostPlatformInDebugAndDevelopment()
	{
		UnrealTargetPlatform[] platforms = UnrealTargetPlatform.GetValidPlatforms();
		ProjectTarget program = CreateTarget("Program", TargetType.Program, platforms);

		ProjectTargetMatrixEntry[] expected = [new(UnrealTargetConfiguration.Debug, BuildHostPlatform.Current.Platform, program), new(UnrealTargetConfiguration.Development, BuildHostPlatform.Current.Platform, program)];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.Rider([]), platforms, [program]));
		CollectionAssert.AreEqual(expected, Enumerate(CreateVSWorkspacePolicy([]), platforms, [program]));
	}

	/// <summary>
	/// Checks that the Rider and Visual Studio workspace policies exclude an editor target from Test and Shipping and from every platform other than the host
	/// </summary>
	[TestMethod]
	public void EditorTargetIsExcludedFromTestAndShippingAndFromPlatformsOtherThanHost()
	{
		UnrealTargetPlatform[] platforms = UnrealTargetPlatform.GetValidPlatforms();
		ProjectTarget editor = CreateTarget("Editor", TargetType.Editor, platforms);

		ProjectTargetMatrixEntry[] expected = [.. s_configurations.Except([UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping]).Select(configuration => new ProjectTargetMatrixEntry(configuration, BuildHostPlatform.Current.Platform, editor))];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.Rider([]), platforms, [editor]));
		CollectionAssert.AreEqual(expected, Enumerate(CreateVSWorkspacePolicy([]), platforms, [editor]));
	}

	/// <summary>
	/// Checks that -TargetTypes=Game excludes the editor, client, server and program targets, which are included without the filter
	/// </summary>
	[TestMethod]
	public void TargetTypesGameExcludesEditorClientServerAndProgramTargets()
	{
		UnrealTargetPlatform[] platforms = [BuildHostPlatform.Current.Platform];
		ProjectTarget[] targets = [.. Enum.GetValues<TargetType>().Select(targetType => CreateTarget(targetType.ToString(), targetType, platforms))];

		TargetType[] gameOnly = [TargetType.Game];
		ProjectTargetMatrixPolicy[] filteredPolicies = [ProjectTargetMatrixPolicy.Rider(gameOnly), CreateVSWorkspacePolicy(gameOnly)];
		foreach (ProjectTargetMatrixPolicy policy in filteredPolicies)
		{
			CollectionAssert.AreEquivalent(gameOnly, GetTargetTypes(Enumerate(policy, platforms, targets)));
		}
		ProjectTargetMatrixPolicy[] unfilteredPolicies = [ProjectTargetMatrixPolicy.Rider([]), CreateVSWorkspacePolicy([])];
		foreach (ProjectTargetMatrixPolicy policy in unfilteredPolicies)
		{
			CollectionAssert.AreEquivalent(Enum.GetValues<TargetType>(), GetTargetTypes(Enumerate(policy, platforms, targets)));
		}
	}

	/// <summary>
	/// Checks that the Rider and Visual Studio workspace policies include a game target that supports only the host platform on no other platform
	/// </summary>
	[TestMethod]
	public void GameTargetSupportingOnlyHostPlatformIsIncludedOnlyOnHostPlatform()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		UnrealTargetPlatform hostPlatform = platforms[0];
		ProjectTarget game = CreateTarget("Game", TargetType.Game, [hostPlatform]);

		ProjectTargetMatrixEntry[] expected = [.. s_configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, hostPlatform, game))];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.Rider([]), platforms, [game]));
		CollectionAssert.AreEqual(expected, Enumerate(CreateVSWorkspacePolicy([]), platforms, [game]));
	}

	/// <summary>
	/// Checks that the target-platform-configuration order visits each target in turn, on its own platforms in their order, without the platforms outside the matrix
	/// </summary>
	[TestMethod]
	public void TargetPlatformConfigurationOrderVisitsEachTargetOnItsOwnPlatformOrderWithoutPlatformsOutsideTheMatrix()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		UnrealTargetPlatform outsidePlatform = UnrealTargetPlatform.GetValidPlatforms().First(platform => !platforms.Contains(platform));
		ProjectTarget otherFirst = CreateTarget("GameA", TargetType.Game, [platforms[1], outsidePlatform, platforms[0]]);
		ProjectTarget hostOnly = CreateTarget("GameB", TargetType.Game, [platforms[0]]);
		ProjectTargetMatrixPolicy policy = new() { Order = ProjectTargetMatrixOrder.TargetPlatformConfiguration, TargetPlatforms = target => target.SupportedPlatforms };

		ProjectTargetMatrixEntry[] expected =
		[
			.. s_configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, platforms[1], otherFirst)),
			.. s_configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, platforms[0], otherFirst)),
			.. s_configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, platforms[0], hostOnly)),
		];
		CollectionAssert.AreEqual(expected, Enumerate(policy, platforms, [otherFirst, hostOnly]));
	}

	/// <summary>
	/// Checks that the Visual Studio Code policy removes Win64 from the platforms of a target's rules on the Mac and Linux hosts
	/// </summary>
	[TestMethod]
	public void VSCodePolicyRemovesWin64FromRulesPlatformsOnMacAndLinuxHosts()
	{
		UnrealTargetPlatform[] platforms = UnrealTargetPlatform.GetValidPlatforms();
		ProjectTarget game = CreateTarget("Game", TargetType.Game, platforms);
		UnrealTargetPlatform[] rulesPlatforms = GetGameRulesPlatforms(platforms);
		CollectionAssert.Contains(rulesPlatforms, UnrealTargetPlatform.Win64);

		UnrealTargetPlatform[] expected = [.. rulesPlatforms.Where(platform => platform != UnrealTargetPlatform.Win64)];
		UnrealTargetPlatform[] hostPlatforms = [UnrealTargetPlatform.Mac, UnrealTargetPlatform.Linux];
		foreach (UnrealTargetPlatform hostPlatform in hostPlatforms)
		{
			CollectionAssert.AreEqual(expected, GetPlatforms(ProjectTargetMatrixPolicy.VSCode(hostPlatform), game, platforms));
		}
	}

	/// <summary>
	/// Checks that the Visual Studio Code policy keeps every platform of a target's rules, Win64 included, on the Win64 host
	/// </summary>
	[TestMethod]
	public void VSCodePolicyKeepsWin64InRulesPlatformsOnWin64Host()
	{
		UnrealTargetPlatform[] platforms = UnrealTargetPlatform.GetValidPlatforms();
		ProjectTarget game = CreateTarget("Game", TargetType.Game, platforms);
		UnrealTargetPlatform[] rulesPlatforms = GetGameRulesPlatforms(platforms);
		CollectionAssert.Contains(rulesPlatforms, UnrealTargetPlatform.Win64);

		CollectionAssert.AreEqual(rulesPlatforms, GetPlatforms(ProjectTargetMatrixPolicy.VSCode(UnrealTargetPlatform.Win64), game, platforms));
	}

	/// <summary>
	/// Checks that the legacy Xcode policy includes only the Mac, IOS and TVOS platforms
	/// </summary>
	[TestMethod]
	public void XcodeLegacyPolicyIncludesOnlyMacIOSAndTVOS()
	{
		ProjectTargetMatrixPolicy policy = ProjectTargetMatrixPolicy.XcodeLegacy with { CheckInstalledPlatformInfo = false, CheckSdk = false };

		UnrealTargetPlatform[] included = [.. UnrealTargetPlatform.GetValidPlatforms().Where(policy.IsValidPlatform)];
		UnrealTargetPlatform[] expected = [UnrealTargetPlatform.Mac, UnrealTargetPlatform.IOS, UnrealTargetPlatform.TVOS];
		CollectionAssert.AreEquivalent(expected, included);
	}

	/// <summary>
	/// Checks that the Rider and Visual Studio workspace policies throw a BuildException for a target without rules, with and without -TargetTypes=Game
	/// </summary>
	[TestMethod]
	public void TargetWithoutRulesThrowsBuildExceptionInRiderAndVSWorkspacePoliciesWithAndWithoutTargetTypesGame()
	{
		UnrealTargetPlatform[] platforms = [BuildHostPlatform.Current.Platform];
		ProjectTarget target = CreateTargetWithoutRules("NoRules", platforms);

		TargetType[] gameOnly = [TargetType.Game];
		ProjectTargetMatrixPolicy[] policies = [ProjectTargetMatrixPolicy.Rider([]), ProjectTargetMatrixPolicy.Rider(gameOnly), CreateVSWorkspacePolicy([]), CreateVSWorkspacePolicy(gameOnly)];
		foreach (ProjectTargetMatrixPolicy policy in policies)
		{
			Assert.ThrowsExactly<BuildException>(() => Enumerate(policy, platforms, [target]));
		}
	}

	/// <summary>
	/// Checks that the target-configuration-platform order visits each target in turn, then each configuration, then the platforms of the target
	/// </summary>
	[TestMethod]
	public void TargetConfigurationPlatformOrderVisitsEachTargetThenEachConfigurationThenItsPlatforms()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		ProjectTarget[] targets = [CreateTarget("GameA", TargetType.Game, platforms), CreateTarget("GameB", TargetType.Game, platforms)];
		ProjectTargetMatrixPolicy policy = new() { Order = ProjectTargetMatrixOrder.TargetConfigurationPlatform, TargetPlatforms = target => target.SupportedPlatforms };

		ProjectTargetMatrixEntry[] expected = [.. targets.SelectMany(target => s_configurations.SelectMany(configuration => platforms.Select(platform => new ProjectTargetMatrixEntry(configuration, platform, target))))];
		CollectionAssert.AreEqual(expected, Enumerate(policy, platforms, targets));
	}

	/// <summary>
	/// Checks that a configuration filter that rejects Debug removes exactly the Debug entries in every order
	/// </summary>
	[TestMethod]
	public void ConfigurationFilterRejectingDebugExcludesDebugInEveryOrder()
	{
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		ProjectTarget[] targets = [CreateTarget("GameA", TargetType.Game, platforms), CreateTarget("GameB", TargetType.Game, platforms)];

		foreach (ProjectTargetMatrixOrder order in Enum.GetValues<ProjectTargetMatrixOrder>())
		{
			ProjectTargetMatrixEntry[] unfiltered = Enumerate(new() { Order = order }, platforms, targets);
			Assert.AreEqual(targets.Length * platforms.Length, unfiltered.Count(entry => entry.Configuration == UnrealTargetConfiguration.Debug), order.ToString());

			ProjectTargetMatrixEntry[] expected = [.. unfiltered.Where(entry => entry.Configuration != UnrealTargetConfiguration.Debug)];
			ProjectTargetMatrixPolicy policy = new() { Order = order, ConfigurationFilter = configuration => configuration != UnrealTargetConfiguration.Debug };
			CollectionAssert.AreEqual(expected, Enumerate(policy, platforms, targets), order.ToString());
		}
	}

	/// <summary>
	/// Checks that the Development-last configurations are every configuration but Unknown and Development in enum order, then Development
	/// </summary>
	[TestMethod]
	public void DevelopmentLastConfigurationsAreDebugDebugGameTestShippingThenDevelopment()
	{
		UnrealTargetConfiguration[] expected = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown && configuration != UnrealTargetConfiguration.Development), UnrealTargetConfiguration.Development];
		UnrealTargetConfiguration[] namedConfigurations = [UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.DebugGame, UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping, UnrealTargetConfiguration.Development];
		CollectionAssert.AreEqual(namedConfigurations, expected);

		UnrealTargetConfiguration[] actual = [.. ProjectTargetMatrix.DevelopmentLastConfigurations];
		CollectionAssert.AreEqual(expected, actual);
	}

	/// <summary>
	/// Checks that the custom targets policy visits each target in Debug, DebugGame, Test and Shipping, then Development, when the engine is not installed
	/// </summary>
	[TestMethod]
	public void CustomTargetsPolicyVisitsEachTargetInDebugDebugGameTestShippingThenDevelopmentWhenTheEngineIsNotInstalled()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		UnrealTargetPlatform[] platforms = [BuildHostPlatform.Current.Platform];
		ProjectTarget[] targets = [CreateTarget("Game", TargetType.Game, platforms), CreateTarget("Editor", TargetType.Editor, platforms)];
		UnrealTargetConfiguration[] configurations = [UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.DebugGame, UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping, UnrealTargetConfiguration.Development];

		ProjectTargetMatrixEntry[] expected = [.. targets.SelectMany(target => configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, platforms[0], target)))];
		ProjectTargetMatrixEntry[] actual = [.. ProjectTargetMatrix.Enumerate(ProjectTargetMatrixPolicy.CustomTargets, ProjectTargetMatrix.DevelopmentLastConfigurations, platforms, targets)];
		CollectionAssert.AreEqual(expected, actual);
	}

	/// <summary>
	/// Checks that the CMake policy visits the entries of the custom targets policy without the entries that its skip delegate rejects, when the engine is not installed
	/// </summary>
	[TestMethod]
	public void CMakePolicySkipsOnlyTheEntriesItsSkipRejectsWhenTheEngineIsNotInstalled()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		UnrealTargetPlatform[] platforms = GetHostAndOtherPlatform();
		ProjectTarget[] targets = [CreateTarget("GameA", TargetType.Game, platforms), CreateTarget("GameB", TargetType.Game, platforms)];
		Func<UnrealTargetConfiguration, UnrealTargetPlatform, ProjectTarget, bool> skip = (configuration, platform, target) => (configuration == UnrealTargetConfiguration.Test && platform == platforms[1]) || (configuration == UnrealTargetConfiguration.Debug && target == targets[1]);

		ProjectTargetMatrixEntry[] all = Enumerate(ProjectTargetMatrixPolicy.CustomTargets, platforms, targets);
		CollectionAssert.AreEqual(all, Enumerate(ProjectTargetMatrixPolicy.CMake((_, _, _) => false), platforms, targets));

		ProjectTargetMatrixEntry[] expected = [.. all.Where(entry => !skip(entry.Configuration, entry.Platform, entry.Target))];
		Assert.AreEqual(targets.Length + platforms.Length, all.Length - expected.Length);
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.CMake(skip), platforms, targets));
	}

	/// <summary>
	/// Checks that the Makefile policy visits the union of a target's supported and extra supported platforms once each in name order, in every configuration of the matrix, when the engine is not installed
	/// </summary>
	[TestMethod]
	public void MakefilePolicyVisitsSupportedAndExtraSupportedPlatformsOnceInNameOrderInEveryConfigurationButUnknownWhenTheEngineIsNotInstalled()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		ProjectTarget target = CreateTarget("Game", TargetType.Game, [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Android, UnrealTargetPlatform.Linux]);
		target.ExtraSupportedPlatforms.AddRange([UnrealTargetPlatform.Mac, UnrealTargetPlatform.Android, UnrealTargetPlatform.IOS]);
		UnrealTargetPlatform[] platforms = [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Android, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac, UnrealTargetPlatform.IOS];
		UnrealTargetPlatform[] nameOrder = [UnrealTargetPlatform.Android, UnrealTargetPlatform.IOS, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac, UnrealTargetPlatform.Win64];

		ProjectTargetMatrixEntry[] expected = [.. nameOrder.SelectMany(platform => s_configurations.Select(configuration => new ProjectTargetMatrixEntry(configuration, platform, target)))];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.Makefile, platforms, [target]));
	}

	/// <summary>
	/// Checks that the Makefile policy throws a BuildException for a target without rules
	/// </summary>
	[TestMethod]
	public void MakefilePolicyThrowsBuildExceptionForATargetWithoutRules()
	{
		UnrealTargetPlatform[] platforms = [BuildHostPlatform.Current.Platform];
		ProjectTarget target = CreateTargetWithoutRules("NoRules", platforms);

		Assert.ThrowsExactly<BuildException>(() => Enumerate(ProjectTargetMatrixPolicy.Makefile, platforms, [target]));
	}

	/// <summary>
	/// Checks that the CodeLite workspace policy visits each configuration, then each target, without filtering editor or program targets, when the engine is not installed
	/// </summary>
	[TestMethod]
	public void CodeLiteWorkspacePolicyVisitsEachConfigurationThenEachTargetWhenTheEngineIsNotInstalled()
	{
		AssertInconclusiveIfTheEngineIsInstalled();
		UnrealTargetPlatform[] platforms = [BuildHostPlatform.Current.Platform];
		ProjectTarget[] targets = [CreateTarget("Editor", TargetType.Editor, platforms), CreateTarget("Program", TargetType.Program, platforms)];

		ProjectTargetMatrixEntry[] expected = [.. s_configurations.SelectMany(configuration => targets.Select(target => new ProjectTargetMatrixEntry(configuration, platforms[0], target)))];
		CollectionAssert.AreEqual(expected, Enumerate(ProjectTargetMatrixPolicy.CodeLiteWorkspace, platforms, targets));
	}

	/// <summary>
	/// Checks that -NoDebugConfigs makes the platform and configuration check exclude Debug and DebugGame
	/// </summary>
	[TestMethod]
	public void NoDebugConfigsExcludesDebugAndDebugGame()
	{
		AssertArgumentExcludes("-NoDebugConfigs", UnrealTargetConfiguration.Debug, UnrealTargetConfiguration.DebugGame);
	}

	/// <summary>
	/// Checks that -NoShippingConfigs makes the platform and configuration check exclude Test and Shipping
	/// </summary>
	[TestMethod]
	public void NoShippingConfigsExcludesTestAndShipping()
	{
		AssertArgumentExcludes("-NoShippingConfigs", UnrealTargetConfiguration.Test, UnrealTargetConfiguration.Shipping);
	}

	/// <summary>
	/// Checks that -NoDevelopmentConfigs makes the platform and configuration check exclude Development
	/// </summary>
	[TestMethod]
	public void NoDevelopmentConfigsExcludesDevelopment()
	{
		AssertArgumentExcludes("-NoDevelopmentConfigs", UnrealTargetConfiguration.Development);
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
	/// Checks that a command-line argument excludes exactly the given configurations of a target that supports every configuration on the host platform
	/// </summary>
	/// <param name="argument">The command-line argument</param>
	/// <param name="excluded">The configurations the argument excludes</param>
	private static void AssertArgumentExcludes(string argument, params UnrealTargetConfiguration[] excluded)
	{
		// BuildConfiguration.xml can turn configurations off, so turn all of them on first. The last argument wins.
		string[] includeAll = ["-DebugConfigs", "-DevelopmentConfigs", "-ShippingConfigs"];
		UnrealTargetConfiguration[] included = GetIncludedConfigurations(includeAll);
		if (included.Length == 0)
		{
			Assert.Inconclusive($"The SDK of {BuildHostPlatform.Current.Platform} is not valid on this machine");
		}
		CollectionAssert.AreEqual(s_configurations, included);

		UnrealTargetConfiguration[] expected = [.. s_configurations.Except(excluded)];
		CollectionAssert.AreEqual(expected, GetIncludedConfigurations([.. includeAll, argument]));
	}

	/// <summary>
	/// Gets the configurations that the platform and configuration check includes on the host platform while the current generator has the given arguments
	/// </summary>
	/// <param name="arguments">The command-line arguments of the generator</param>
	/// <returns>The included configurations</returns>
	private static UnrealTargetConfiguration[] GetIncludedConfigurations(string[] arguments)
	{
		UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
		ProjectTarget target = CreateTarget("Game", TargetType.Game, [hostPlatform]);
		target.ExtraSupportedConfigurations.AddRange(s_configurations);

		TestProjectFileGenerator generator = new();
		generator.Configure(arguments);
		ProjectFileGenerator.Current = generator;
		return [.. s_configurations.Where(configuration => ProjectTargetMatrix.IsValidPlatformAndConfiguration(target, hostPlatform, configuration))];
	}

	/// <summary>
	/// Creates the Visual Studio workspace policy without target description data
	/// </summary>
	/// <param name="targetTypes">The target types to include, or empty for every type</param>
	/// <returns>The policy</returns>
	private static ProjectTargetMatrixPolicy CreateVSWorkspacePolicy(TargetType[] targetTypes)
	{
		return ProjectTargetMatrixPolicy.VSWorkspace(targetTypes, (_, _, _) => false);
	}

	/// <summary>
	/// Enumerates the matrix of every configuration with a policy
	/// </summary>
	/// <param name="policy">The policy</param>
	/// <param name="platforms">The platforms</param>
	/// <param name="targets">The targets</param>
	/// <returns>The entries in the order of the policy</returns>
	private static ProjectTargetMatrixEntry[] Enumerate(ProjectTargetMatrixPolicy policy, UnrealTargetPlatform[] platforms, ProjectTarget[] targets)
	{
		return [.. ProjectTargetMatrix.Enumerate(policy, s_configurations, platforms, targets)];
	}

	/// <summary>
	/// Gets the platforms that a policy visits for a target in the target-platform-configuration order
	/// </summary>
	/// <param name="policy">The policy</param>
	/// <param name="target">The target</param>
	/// <param name="platforms">The platforms of the matrix</param>
	/// <returns>The platforms in the order they are visited</returns>
	private static UnrealTargetPlatform[] GetPlatforms(ProjectTargetMatrixPolicy policy, ProjectTarget target, UnrealTargetPlatform[] platforms)
	{
		return [.. policy.GetPlatforms(target, platforms)];
	}

	/// <summary>
	/// Gets the distinct target types of entries
	/// </summary>
	/// <param name="entries">The entries</param>
	/// <returns>The target types</returns>
	private static TargetType[] GetTargetTypes(IEnumerable<ProjectTargetMatrixEntry> entries)
	{
		return [.. entries.Select(entry => entry.Target.TargetRules?.Type).OfType<TargetType>().Distinct()];
	}

	/// <summary>
	/// Gets the host platform and another valid platform
	/// </summary>
	/// <returns>The host platform, then the other platform</returns>
	private static UnrealTargetPlatform[] GetHostAndOtherPlatform()
	{
		UnrealTargetPlatform hostPlatform = BuildHostPlatform.Current.Platform;
		return [hostPlatform, UnrealTargetPlatform.GetValidPlatforms().First(platform => platform != hostPlatform)];
	}

	/// <summary>
	/// Creates a target with the rules of a target type
	/// </summary>
	/// <param name="name">The name of the target</param>
	/// <param name="targetType">The target type</param>
	/// <param name="supportedPlatforms">The platforms the target supports</param>
	/// <returns>The target</returns>
	private static ProjectTarget CreateTarget(string name, TargetType targetType, UnrealTargetPlatform[] supportedPlatforms)
	{
		TargetRules rules = s_targetRules[targetType];
		DirectoryReference directory = DirectoryReference.GetCurrentDirectory();
		return new ProjectTarget(FileReference.Combine(directory, $"{name}.Target.cs"), FileReference.Combine(directory, $"{name}.vcxproj"), null, rules, supportedPlatforms, (_, _) => rules, (_, _, _) => rules);
	}

	/// <summary>
	/// Creates a target without rules
	/// </summary>
	/// <param name="name">The name of the target</param>
	/// <param name="supportedPlatforms">The platforms the target supports</param>
	/// <returns>The target</returns>
	private static ProjectTarget CreateTargetWithoutRules(string name, UnrealTargetPlatform[] supportedPlatforms)
	{
		TargetRules rules = s_targetRules[TargetType.Game];
		DirectoryReference directory = DirectoryReference.GetCurrentDirectory();
		return new ProjectTarget(FileReference.Combine(directory, $"{name}.Target.cs"), FileReference.Combine(directory, $"{name}.vcxproj"), null, null, supportedPlatforms, (_, _) => rules, (_, _, _) => rules);
	}

	/// <summary>
	/// Gets the platforms of the game target rules that are in a matrix, in the order of the rules
	/// </summary>
	/// <param name="platforms">The platforms of the matrix</param>
	/// <returns>The platforms</returns>
	private static UnrealTargetPlatform[] GetGameRulesPlatforms(UnrealTargetPlatform[] platforms)
	{
		return [.. s_targetRules[TargetType.Game].GetSupportedPlatforms().Where(platforms.Contains)];
	}

	private static readonly UnrealTargetConfiguration[] s_configurations = [.. Enum.GetValues<UnrealTargetConfiguration>().Where(configuration => configuration != UnrealTargetConfiguration.Unknown)];

	private static readonly Dictionary<TargetType, TargetRules> s_targetRules = [];

	private ProjectFileGenerator? _currentGenerator;

	/// <summary>
	/// Project file generator that applies the project generation arguments of a command line
	/// </summary>
	private sealed class TestProjectFileGenerator()
		: RiderProjectFileGenerator(null, new CSharpProjectCache(NullLogger.Instance), new CommandLineArguments([]))
	{
		/// <summary>
		/// Applies the arguments as project file generation does
		/// </summary>
		/// <param name="arguments">The command-line arguments</param>
		public void Configure(string[] arguments)
		{
			bool includeAllPlatforms = false;
			ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, NullLogger.Instance);
		}
	}
}
