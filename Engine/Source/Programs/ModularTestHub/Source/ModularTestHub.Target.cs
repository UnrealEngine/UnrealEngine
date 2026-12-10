// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class ModularTestHubTarget : TargetRules
{
	public ModularTestHubTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		bExplicitTargetForType = true;
		bGenerateProgramProject = true;
		SolutionDirectory = "Programs/ModularTest";
		LaunchModuleName = "ModularTestHub";
		LinkType = TargetLinkType.Modular;

		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		bBuildDeveloperTools = true;
		bUsesSlate = true;

		// Editor targets enable engine plugins by default; keep the hub lean and explicit.
		bAllowEnginePluginsEnabledByDefault = false;

		EnablePlugins.Add("ModularTestFramework");
		EnablePlugins.Add("ModularTestResolver");
		EnablePlugins.Add("ModularTestRunnerEditor");
		EnablePlugins.Add("ModularTestFrameworkTests");
		EnablePlugins.Add("ModularTestUnmountFixture");
		EnablePlugins.Add("ModularTestRunnerUITests");

		// In-process PIE runs listen-server style; the default GameNetDriver is OnlineSubsystemUtils' IpNetDriver.
		EnablePlugins.Add("OnlineSubsystemUtils");

		// Companions are mounted on demand, so a companion whose modules were never compiled into this binary
		// cannot be hosted here at all. Build them all rather than extending the list above per companion.
		bEnableAllTestPlugins = true;

		string BaseExeName = "ModularTestHub";
		OutputFile = "Binaries/" + Platform.ToString() + "/" + BaseExeName;
		if (Configuration != UndecoratedConfiguration)
		{
			OutputFile += "-" + Platform.ToString() + "-" + Configuration.ToString();
		}
		if (Platform == UnrealTargetPlatform.Win64)
		{
			OutputFile += ".exe";
		}
	}
}
