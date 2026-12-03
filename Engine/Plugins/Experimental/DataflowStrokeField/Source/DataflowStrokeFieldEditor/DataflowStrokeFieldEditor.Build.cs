// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class DataflowStrokeFieldEditor : ModuleRules
	{
		public DataflowStrokeFieldEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DataflowCore",
					"DataflowEditor",
					"DataflowEngine",
					"DataflowNodes",
					"DataflowStrokeField",
					"Doodle",
					"DoodleEditor",
					"DynamicMesh",
					"EditorFramework",
					"EditorViewport",
					"GeometryCore",
					"InputCore",
					"InteractiveToolsFramework",
					"ModelingComponents",
					"Slate",
					"SlateCore",
					"UnrealEd",
				}
			);
		}
	}
}
