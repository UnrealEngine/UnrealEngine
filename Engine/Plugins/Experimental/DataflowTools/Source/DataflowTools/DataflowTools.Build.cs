// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
