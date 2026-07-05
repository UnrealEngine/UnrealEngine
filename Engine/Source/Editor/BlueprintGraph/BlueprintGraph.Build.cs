// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class BlueprintGraph : ModuleRules
{
	public BlueprintGraph(ReadOnlyTargetRules Target) : base(Target)
	{
		OverridePackageType = PackageOverrideType.EngineDeveloper;
		 
		PublicDependencyModuleNames.AddRange(
			new string[] { 
				"Core", 
				"CoreUObject", 
				"Engine",
                "InputCore",
				"Slate",
				"DeveloperSettings"
			}
		);

		PrivateDependencyModuleNames.AddRange( 
			new string[] {
				
                "KismetCompiler",
				"EditorFramework",
				"EditorStyle",
				"UnrealEd",
				"DeveloperToolSettings",
                "GraphEditor",
				"SlateCore",
                "Kismet",
                "PropertyEditor",
				"ToolMenus",
				"EditorSubsystem",
				"UMG",
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			[
				"AssetTools",
			]
		);

		DynamicallyLoadedModuleNames.AddRange(
			[
				"AssetTools",
			]
		);

		CircularlyReferencedDependentModules.AddRange(
            new string[] {
                "KismetCompiler",
                "UnrealEd",
                "GraphEditor",
                "Kismet",
            }
		); 
	}
}
