// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UAFDefaultNotifies : ModuleRules
{
	public UAFDefaultNotifies(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",       
				"UAF",          
				"Niagara",      
				"GameplayTags"  
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"RigVM"
			}
		);
	}
}
