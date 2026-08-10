// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanTechMeshEditorTools : ModuleRules
{
	public MetaHumanTechMeshEditorTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"RigLogicModule",
			"MetaHumanCoreTechLib",
			"MetaHumanCoreTech",
			"GeometryFramework",
			"GeometryScriptingCore",
			"GeometryScriptingEditor",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"InterchangeDNA",
			"MeshDescription",
			"SkeletalMeshDescription",
			"StaticMeshDescription",
			"DynamicMesh",
			"GeometryCore",
			"MeshConversion",
			"ModelingComponentsEditorOnly",
			"RenderCore",
		});
	}
}
