// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ArtifactInstaller : ModuleRules
{
	public ArtifactInstaller(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "ArtifactDownloader" });
		PrivateDependencyModuleNames.AddRange(new string[] { "AssetRegistry", "UnrealEd" });
	}
}
