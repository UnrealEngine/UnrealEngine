// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AssetPermissions : ModuleRules
{
	public AssetPermissions(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"EditorSubsystem",
			}
		);
	}
}