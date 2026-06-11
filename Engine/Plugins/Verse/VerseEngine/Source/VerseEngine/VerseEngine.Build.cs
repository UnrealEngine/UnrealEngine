// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseEngine : ModuleRules
{
	public VerseEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI);

		//bMergeUnityFiles = false;
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
	
		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"uLangCore",
				"VerseNative",
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"NetCore",
				"Niagara",
				"Solaris",
				"Verse",
				"VerseRestricted",
				"VersePredicts",
				"VerseSimulationMetadata",
				// ... add private dependencies that you statically link with here ...	
			}
			);

		SetupModulePhysicsSupport(Target);
		SetupIrisSupport(Target);
	}
}
