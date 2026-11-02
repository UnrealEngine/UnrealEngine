// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// UE59 AIX-2/AIX-3: a console program that drives the never-modal and result-file paths (Core only, like BlankProgram).
[SupportedPlatforms("Win64")]
public class UE59AgentModeTestTarget : TargetRules
{
	public UE59AgentModeTestTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "UE59AgentModeTest";
		bBuildDeveloperTools = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileAgainstApplicationCore = false;
		bCompileICU = false;
		bIsBuildingConsoleApplication = true;
	}
}
