// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class SkeletalMeshEditor : ModuleRules
{
	public SkeletalMeshEditor(ReadOnlyTargetRules Target) : base(Target)
	{
        PublicDependencyModuleNames.AddRange(
            new string[] {
                "AsyncFunctionResult",
                "Persona",
                "ToolsetCore",
            }
        );

        PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
                "InputCore",
				"Slate",
				"SlateCore",
				"EditorFramework",
				"EditorInteractiveToolsFramework",
                "UnrealEd",
                "DeveloperToolSettings",
                "SkeletonEditor",
                "Kismet",
                "KismetWidgets",
                "ActorPickerMode",
                "SceneDepthPickerMode",
                "MainFrame",
                "DesktopPlatform",
                "PropertyEditor",
                "RHI",
                "ClothingSystemRuntimeCommon",
                "ClothingSystemEditorInterface",
				"ClothingSystemRuntimeInterface",
				"SkeletalMeshUtilitiesCommon",
				"ToolMenus",
				"EditorSubsystem",
				"StatusBar",
				"PhysicsUtilities",
				"InterchangeCore",
				"InterchangeEngine",
				"WorkspaceMenuStructure",
				"TypedElementRuntime",
				"AnimationCore",
				"AnimGraphRuntime",
				"AssetTools",
				"MeshDescription",
				"MeshReductionInterface",
				"SkeletalMeshDescription",
				"StaticMeshDescription"
			}
		);
	}
}
