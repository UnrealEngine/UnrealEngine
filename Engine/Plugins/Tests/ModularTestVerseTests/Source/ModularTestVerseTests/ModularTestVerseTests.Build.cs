// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
