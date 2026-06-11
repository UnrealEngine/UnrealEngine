// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseGameplayDebug : ModuleRules
{
	public VerseGameplayDebug(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
	
		// NOTE: Do not add Verse script files to the VerseGameplayDebug module. Setting VerseGameplayDebug.Build.cs 'CanContainVerse' true
		// will cause compilation errors for Valkyrie common which must include VerseGameplayDebug even when verse is not enabled.

		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseInterface",
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				// ... add private dependencies that you statically link with here ...	
			}
			);
	}
}
