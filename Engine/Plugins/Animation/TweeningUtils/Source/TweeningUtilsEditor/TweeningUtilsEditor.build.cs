// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TweeningUtilsEditor : ModuleRules
{
	public TweeningUtilsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", 
			"CurveEditor",
			"InputCore",
			"SlateCore",
			"Slate"
		});
		
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			
		});
	}
}
