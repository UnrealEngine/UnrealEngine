// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class SubobjectDataInterface : ModuleRules
{
	public SubobjectDataInterface(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			[
				"Core",
				"CoreUObject",
				"TypedElementFramework"
			]
		);

		PrivateDependencyModuleNames.AddRange(
			[
				"AssetRegistry",
				"Engine",
			]
		);

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				[
					"EditorFramework",
					"TypedElementFramework"
				]
			);

			PrivateIncludePathModuleNames.AddRange(
				[
					"BlueprintGraph",
					"GameProjectGeneration", // FGameProjectGenerationModule, name-loaded
					"LevelEditor",
					"UnrealEd", // header-inline FComponentEditorUtils::ApplyDefaultValueChange, INameValidatorInterface; linked symbols go through ISubobjectDataBridge
				]
			);
		}
	}
}
