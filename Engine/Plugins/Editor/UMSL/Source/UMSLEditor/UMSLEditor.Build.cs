// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMSLEditor : ModuleRules
{
	public UMSLEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AppFramework",
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
				"GraphEditor",
				"InputCore",
				"MaterialEditor",
				"PropertyEditor",
				"RHI",
				"Slate",
				"SlateCore",
				"ToolsetRegistry",
				"UMSL",
				"UnrealEd",
			}
		);
	}
}
