// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MeshPartitionEditor : ModuleRules
{
	public MeshPartitionEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicIncludePaths.AddRange(
			new string[] {
			}
			);
		
		PrivateIncludePaths.AddRange(
			new string[] {
			}
			);
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"EditorSubsystem",
				"ModelingComponents", // IMeshSculptLayersManager
				"MeshPartition",
				"ToolsetCore", // IToolsetProvider, FToolsetRegistration
			}
			);
			
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActionableMessage",
				"CoreUObject",
				"DynamicMesh",
				"EditorFramework",
				"Engine",
				"GeometryCore",
				"GeometryFramework",
				"GeometryAlgorithms",
				"GeometryScriptingEditor",
				"ImageCore",
				"InputCore",
				"MeshPartitionCompute",
				"MeshConversion",
				"MeshConversionEngineTypes",
				"MeshDescription",
				"ModelingOperators",
				"ModelingComponentsEditorOnly",
				"ModelingToolsEditorMode",
				"NaniteUtilities",
				"PhysicsCore",
				"RenderCooker",
				"RenderCore",
				"Renderer",
				"RHI",
				"ToolMenus",
				"Slate",
				"SlateCore",
				"SourceControl",
				"StaticMeshDescription",
				"TypedElementFramework",
				"TypedElementRuntime",
				"UnrealEd",
				"BlueprintGraph",
				"Projects",
				"LevelEditor",
				"SceneOutliner",
				"DerivedDataCache",
				"CQTest",
				"Foliage",
				"VEUVCore",
				"JOULECore",
				"JOULEViz",
			}
			);

		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
			}
			);
	}
}
