// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VersePrint : ModuleRules
{
	public VersePrint(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Verse", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		bRequiresImplementModule = true;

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
				// ... add other public dependencies that you statically link with here ...
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Solaris",
				"Verse",
				"VerseColors",
				"VerseNative",
				"VersePredicts",
				// ... add private dependencies that you statically link with here ...	
			}
			);
	}
}
