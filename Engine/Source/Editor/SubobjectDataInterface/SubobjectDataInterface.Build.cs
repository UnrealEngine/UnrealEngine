// Copyright Epic Games, Inc. All Rights Reserved.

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
					"BlueprintGraph",
					"EditorFramework",
					"TypedElementFramework"
				]
			);

			PrivateIncludePathModuleNames.AddRange(
				[
					"GameProjectGeneration", // FGameProjectGenerationModule, name-loaded
					"LevelEditor",
					"UnrealEd", // header-inline FComponentEditorUtils::ApplyDefaultValueChange, INameValidatorInterface; linked symbols go through ISubobjectDataBridge
				]
			);
		}
	}
}
