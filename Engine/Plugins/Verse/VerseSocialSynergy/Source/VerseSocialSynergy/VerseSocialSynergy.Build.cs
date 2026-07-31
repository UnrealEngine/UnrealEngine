// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseSocialSynergy : ModuleRules
{
	public VerseSocialSynergy(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		SetupVerse("/UnrealEngine.com/Social", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange([
			"Core",
			"Verse",
			"VerseNative",
			"AgentGroup",
			"Entity",
			"EntitySimulation",
			"OnlineServicesInterface",
			"Party",
		]);
		
		PrivateDependencyModuleNames.AddRange([
			"CoreUObject",
			"Engine",
			"uLangCore",
		]);
	}
}
