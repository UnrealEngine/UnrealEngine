// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanTechEditInteractiveTools : ModuleRules
{
	public MetaHumanTechEditInteractiveTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"InteractiveToolsFramework",
			"CharacterEditTools",
			"CharacterEditInteractiveTools",
			"MetaHumanTechEditTools",
			"MetaHumanCoreTechLib",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"EditorInteractiveToolsFramework",
			"InputCore",
			"UnrealEd",
			"PropertyEditor",
			"AssetRegistry",
			"AssetTools",
			"ContentBrowser",
			"GeometryCore",
			"GeometryFramework",
			"MeshConversion",
			"MeshDescription",
			"StaticMeshDescription",
			"ModelingComponents",
			"RigLogicModule",
			"Slate",
			"SlateCore",
		});
	}
}
