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
				"DeveloperSettings",
				"EditorFramework", // FListenerManager base for public StructureEditorUtils.h/EnumEditorUtils.h
			}
		);

		PrivateDependencyModuleNames.AddRange( 
			new string[] {
				
                "KismetCompiler",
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
				"JsonObjectGraph",
				"AssetRegistry",
				"EngineSettings",
				"FieldNotification",
				"TypedElementFramework",
				"TypedElementRuntime",
			}
		);

		PublicIncludePathModuleNames.AddRange(
			[
				"ClassViewer",
			]
		);

		PrivateIncludePathModuleNames.AddRange(
			[
				"AssetTools",
				"Analytics",
				"Blutility",
				"LevelEditor",
			]
		);

		DynamicallyLoadedModuleNames.AddRange(
			[
				"AssetTools",
				"Blutility",
				"ClassViewer",
				"LevelEditor",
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
