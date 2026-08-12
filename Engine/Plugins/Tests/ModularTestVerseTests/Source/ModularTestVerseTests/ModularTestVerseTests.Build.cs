// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModularTestVerseTests : ModuleRules
{
	public ModularTestVerseTests(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/ModularTestVerseTests", VerseScope.InternalAPI);
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ModularTestFramework",
			"ModularTestVerse",
			"VerseNative",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ModularTestRunner",
			"Solaris",
			"SolarisLoadCompiler",
			"uLangCore",
		});
	}
}
