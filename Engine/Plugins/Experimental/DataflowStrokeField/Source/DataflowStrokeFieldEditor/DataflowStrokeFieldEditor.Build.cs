// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
