// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestVerse : ModuleRules
{
	public ModularTestVerse(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/ModularTestVerse", VerseScope.InternalAPI, VerseVNI.Disabled);
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
			"VerseNative",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"ModularTestRunner",
			"Solaris",
			"SolarisLoadCompiler",
			"VerseVMCodeGen",
			"Projects",
			"uLangCore",
		});
	}
}
