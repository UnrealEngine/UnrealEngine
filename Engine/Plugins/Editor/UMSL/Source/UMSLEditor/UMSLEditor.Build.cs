// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
