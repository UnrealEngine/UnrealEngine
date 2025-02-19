// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ZenWidgets : ModuleRules
{
	public ZenWidgets(ReadOnlyTargetRules Target)
		 : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"InputCore",
				"Json",
				"Projects",	
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"Zen",
			});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
