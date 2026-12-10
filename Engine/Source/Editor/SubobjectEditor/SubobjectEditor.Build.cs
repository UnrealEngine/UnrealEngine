// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class SubobjectEditor : ModuleRules
{
	public SubobjectEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"SubobjectDataInterface",
				"Kismet",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"BlueprintGraph",
				"EditorStyle",
				"Engine",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"InputCore",
				"KismetWidgets",
				"EditorWidgets",
				"EditorFramework",
				"GraphEditor",
				"ToolMenus",
				"ToolWidgets",
				"TypedElementFramework"
			}
		);
		
		PrivateIncludePathModuleNames.AddRange(
			[
				"GameProjectGeneration", // FGameProjectGenerationModule, name-loaded
			]
		);

		if(Target.bWithLiveCoding)
		{
			PrivateIncludePathModuleNames.Add("LiveCoding");
		}
	}
}
