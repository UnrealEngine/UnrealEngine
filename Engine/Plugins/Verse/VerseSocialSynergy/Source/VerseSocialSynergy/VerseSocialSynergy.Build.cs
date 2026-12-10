// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
