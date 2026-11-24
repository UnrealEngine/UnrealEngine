// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimationValidationTests : ModuleRules
{
	public AnimationValidationTests(ReadOnlyTargetRules Target) : base(Target)
	{
		// The Public and Internal headers include AnimationBlueprintLibrary, AnimationValidation, Engine and CoreUObject headers
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationBlueprintLibrary",
				"AnimationValidation",
				"Core",
				"CoreUObject",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimGraph",
				"AnimGraphRuntime",
				"AssetRegistry",
				"BlueprintGraph",
				"DataValidation",
				"Json",
				"MessageLog",
				"ModularTestFramework",
				"Persona",
				"UnrealEd",
			}
		);
	}
}
