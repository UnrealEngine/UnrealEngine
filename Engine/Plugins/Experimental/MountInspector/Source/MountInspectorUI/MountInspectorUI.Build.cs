// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MountInspectorUI : ModuleRules
{
	public MountInspectorUI(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"MountInspector",
				"Slate",
				"SlateCore",
				"SlateIM",
			});
	}
}
