// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanTechEditTools : ModuleRules
{
	public MetaHumanTechEditTools(ReadOnlyTargetRules Target) : base(Target)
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
			"CharacterEditTools",
			"MetaHumanTechEditState",
			"AsyncFunctionResult", // SelectBodyMesh returns an async result
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"MetaHumanTechLandmarkTracking",
			"UnrealEd",
			"RHI",
			"InterchangeDNA",
			"AssetRegistry",
			"AssetTools",
			"MetaHumanCharacterPaletteEditor",
			"MeshDescription",
			"SkeletalMeshDescription",
			"StaticMeshDescription",
			"DynamicMesh",
			"GeometryCore",
			"MeshConversion",
			"ModelingComponentsEditorOnly",
			"RenderCore",
			"Projects",
			"RigLogicLib",
		});
	}
}
