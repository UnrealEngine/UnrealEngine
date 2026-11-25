// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DataflowTools : ModuleRules
{
	public DataflowTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DataflowCore",
				"DataflowEditor",
				"DataflowEngine",
				"DynamicMesh",
				"Engine",
				"GeometryCore",
				"GeometryFramework",
				"InteractiveToolsFramework",
				"MeshModelingToolsEditorOnly",
				"ModelingComponents",
				"ModelingComponentsEditorOnly",
				"ModelingToolsEditorMode",
				"Projects",
				"SkeletalMeshModelingTools",
				"Slate",
				"SlateCore"
			}
		);
	}
}
