// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class MetaHumanCharacterEditor : ModuleRules
{
	public MetaHumanCharacterEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"MetaHumanCoreTechLib",
			"RigLogicModule",
		});


		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"UnrealEd",
			"Engine",
			"SlateCore",
			"Slate",
			"InputCore",
			"Projects",
			"AppFramework",
			"AssetDefinition",
			"EditorFramework",
			"InteractiveToolsFramework",
			"EditorInteractiveToolsFramework",
			"ToolMenus",
			"ToolWidgets",
			"StatusBar",
			"ModelingComponents",
			"ModelingComponentsEditorOnly",
			"GeometryCore",
			"EditorScriptingUtilities",
			"EditorSubsystem",
			"PropertyEditor",
			"ImageCore",
			"WidgetRegistration",
			"DeveloperSettings",
			"GeometryFramework",
			"ContentBrowser",
			"ContentBrowserData",
			"Kismet",
			"EditorWidgets",
			"KismetWidgets",
			"SkeletalMeshUtilitiesCommon",
			"DNACalibModule",
			"PerformanceCaptureCore",
			"IKRig",
			"DirectoryWatcher",
			"HairStrandsCore",
			"ChaosClothAssetEngine",
			"MeshDescription",
			"MessageLog",
			"DerivedDataCache",
			"Json",
			"PluginUtils",

			"TextureUtilitiesCommon",

			"StaticMeshDescription",
			"MetaHumanSDKEditor",
			"MetaHumanIdentity",
			"MetaHumanConfig",
			"MetaHumanPipeline",
			"MetaHumanCharacter",
			"MetaHumanCharacterPalette",
			"MetaHumanCharacterPaletteEditor",
			"InterchangeDNA",
			"HTTP",
			"MetaHumanSDKEditor",
			"MetaHumanSDKRuntime",
			"PhysicsCore",
			"LiveLinkInterface",
			"AnimGraphRuntime",
			"GeometryScriptingCore",
			"GeometryScriptingEditor",
			"RenderCore",
		});
	}
}