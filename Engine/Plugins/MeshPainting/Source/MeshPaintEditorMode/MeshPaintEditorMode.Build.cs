// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class MeshPaintEditorMode : ModuleRules
	{
        public MeshPaintEditorMode(ReadOnlyTargetRules Target) : base(Target)
		{
            PrivateIncludePathModuleNames.AddRange(
                new string[] {
                    "LevelEditor",
                }
            );

            PublicDependencyModuleNames.AddRange(
                new string[] {
                    "Slate",
					"SlateCore",
					"EditorSubsystem"
				}
            );

            PrivateDependencyModuleNames.AddRange(
                new string[] {
				    "Core",
				    "CoreUObject",
				    "Engine",
                    "InputCore",
					"EditorFramework",
                    "EditorWidgets",
					"UnrealEd",
					"AssetTools",
					"AssetRegistry",
					"InteractiveToolsFramework",
					"EditorInteractiveToolsFramework",
					"MeshPaintingCore",
					"MeshPaintingToolset",
					"GeometryCollectionEngine",
					"PropertyEditor",
					"MainFrame",
					"DesktopPlatform",
                    "RenderCore",
                    "RHI",
					"ToolWidgets",
					"InterchangeEngine",
					"InterchangePipelines",
					"DynamicMesh",
					"GeometryCore",
					"ImageCore",
					"MeshConversionEngineTypes",
					"Landscape"
				}
            );

        }
    }
}