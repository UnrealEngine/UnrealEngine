// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseSimulationMetadata : ModuleRules
{
	public VerseSimulationMetadata(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI, VerseVNI.Disabled);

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
				"Solaris",
				"Verse",
				"VerseCompiler",
				"VerseVMCodeGen",
				// ... add private dependencies that you statically link with here ...	
			}
			);

		if (Target.bBuildEditor)
		{
			// Required for accessing Editor Permissions state in VerseSimulationAttribConfig
			PrivateDependencyModuleNames.Add("SolarisEditor");
		}

		ShortName = "VSimuMeta";

		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;
	}
}
