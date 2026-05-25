// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeEditor : ModuleRules
{
	public CascadeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"DistCurveEditor",
				"UnrealEd",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetDefinition",
                "AppFramework",
				"AssetRegistry",
				"CascadeRuntime",
				"CollectionManager",
				"ContentBrowser",
				"Core",
				"CoreUObject",
                "InputCore",
				"Engine",
				"Slate",
				"SlateCore",
				"DistCurveEditor",
				"EditorFramework",
				"ApplicationCore",
				"UnrealEd",
				"ToolMenus",
				"PropertyEditor",
				"RHI",
				"RenderCore",
				"PhysicsCore"
			}
		);

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"MainFrame"
			}
		);
	}
}
