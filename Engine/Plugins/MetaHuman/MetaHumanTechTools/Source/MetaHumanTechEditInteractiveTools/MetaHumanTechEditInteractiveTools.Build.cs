// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MetaHumanTechEditInteractiveTools : ModuleRules
{
	public MetaHumanTechEditInteractiveTools(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"InteractiveToolsFramework",
			"CharacterEditInteractiveTools",
			"MetaHumanCoreTechLib",
			"MetaHumanTechEditState",
			"Slate",
			"SlateCore",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CharacterEditTools",
			"MetaHumanTechEditTools",
			"GeometryCore",
			"InputCore",
			"UnrealEd",
			"PropertyEditor",
			"AssetRegistry",
			"AssetTools",
			"GeometryFramework",
			"MeshConversion",
			"MeshDescription",
			"StaticMeshDescription",
			"ModelingComponents",
			"RigLogicModule",
			"MetaHumanTechLandmarkTracking",
			"NNE",
			"MetaHumanImageViewer",
			"RHI",
			"MetaHumanCoreTech",
		});
	}
}
