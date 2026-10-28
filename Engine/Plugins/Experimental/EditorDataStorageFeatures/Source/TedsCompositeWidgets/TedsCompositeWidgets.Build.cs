// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsCompositeWidgets : ModuleRules
{
	public TedsCompositeWidgets(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		ShortName = "TedsCompWidgets";

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] {});
			PrivateIncludePaths.AddRange(new string[] {});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"SlateCore",
					"TypedElementFramework",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Slate",
					"TedsAlerts",
					"TedsQueryStack",
				});
		}
	}
}
