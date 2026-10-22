// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterEditing : ModuleRules
{
	public CharacterEditing(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"DeveloperSettings",
			"EditorSubsystem",
			"Engine",
			"CharacterEditTools",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"AsyncFunctionResult",
			"PythonScriptPlugin",
			"UnrealEd",
		});
	}
}
