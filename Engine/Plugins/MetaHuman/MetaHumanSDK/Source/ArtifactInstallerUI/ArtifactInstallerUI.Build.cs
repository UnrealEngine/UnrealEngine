// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ArtifactInstallerUI : ModuleRules
{
	public ArtifactInstallerUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core" });
		PrivateDependencyModuleNames.AddRange(new string[] { "ArtifactInstaller", "CoreUObject", "InputCore", "Slate", "SlateCore" });
	}
}
