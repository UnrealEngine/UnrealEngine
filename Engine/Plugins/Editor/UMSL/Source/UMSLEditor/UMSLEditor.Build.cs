// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UMSLEditor : ModuleRules
{
	public UMSLEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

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
