// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class PhysicsAssetEditor : ModuleRules
{
	public PhysicsAssetEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.AddRange(
             new string[] {
                "UnrealEd",
                "Persona"
            }
        );

		// Needed by the public PhysicsAssetEditorSubsystem.h and its option structs
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"EditorSubsystem",
				"PhysicsUtilities",
			}
		);

        PrivateDependencyModuleNames.AddRange(
			new string[] {
                "InputCore",
				"RenderCore",
				"Slate",
				"SlateCore",
				"LevelEditor",
				"EditorFramework",
				"UnrealEd",
                "Kismet",
                "Persona",
                "SkeletonEditor",
                "GraphEditor",
                "AnimGraph",
                "AnimGraphRuntime",
                "AdvancedPreviewScene",
                "DetailCustomizations",
                "PinnedCommandList",
				"ToolMenus",
				"PhysicsCore",
				"MeshUtilitiesCommon",
				"ApplicationCore",
				"EditorStyle",
				"ToolWidgets",
				"TypedElementRuntime",
				"EditorInteractiveToolsFramework",
				"InteractiveToolsFramework",
				// PhysicsAssetEditorSubsystem : vertex gathering, asset creation and animation ROM
				"MeshUtilitiesEngine",
				"AssetRegistry",
				"AnimationBlueprintLibrary"
			}
        );
		SetupModulePhysicsSupport(Target);

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"MainFrame",
				"PropertyEditor",
                "MeshUtilities",
			}
		);
	}
}
