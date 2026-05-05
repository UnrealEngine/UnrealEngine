// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UAFLayering : ModuleRules
{
	public UAFLayering(ReadOnlyTargetRules Target) : base(Target)
	{	
		bAllowUETypesInNamespaces = true;
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"UAF",
				"UAFAnimNode"
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				"UAFAnimGraph",
				"RigVM",
				"TraceLog", 
				// ... add private dependencies that you statically link with here ...	
			}
			);
		
		
		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
