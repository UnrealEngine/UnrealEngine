// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityEditor : ModuleRules
	{
		public EntityEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicIncludePaths.AddRange(
			new string[] {
			}
			);

			PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"AssetTools",
				"UnrealEd",
				"Slate",
				"SlateCore",
				"PropertyEditor",
				"PropertyEditorToolkit",
				"Entity",
				"Component",
				"DetailCustomizations",
				"ComponentVisualizers",
				"InteractiveToolsFramework",
				"TypedElementFramework",
				"EpicGamesTemporary",
				"WidgetRegistration",
				"TedsOutliner",
				"PropertyEditor",
				"EditorSubsystem",
				"TedsEverythingPicker",
				"TedsVersePathRegistry",
				"ToolsetCore"
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"AssetDefinition",
				"AssetRegistry",
				"Component",
				"ContentBrowser",
				"ContentBrowserData",
				"ClassViewer",
				"DeveloperSettings",
				"EditorFramework", // ITypedElementDetailsInterface
				"EditorStyle",
				"EditorWidgets",
				"RenderCore",
				"GraphEditor",
				"KismetWidgets",
				"MassCore",
				"MassEntity",
				"PropertyEditor",
				"ToolMenus",
				"BlueprintGraph",
				"Solaris",
				"SolarisLoadCompiler",
				"SolarisEditor",
				"SubobjectEditor",
				"Kismet",
				"EntityLevel",
				"EntityMetaData", // The Entity Metadata viewer tab
				"EntityStreaming",
				"VerseAssets",
				"VerseNative",
				"VerseColors",
				"VerseTags",
				"VerseTagsEditor",
				"PlacementMode",
				"TedsAlerts",
				"TedsPropertyEditor",
				"TedsTypedElementBridge",
				"ToolWidgets",
				"TypedElementRuntime",
				"GameProjectGeneration",
				"Projects",
				"GameFeatures",
				"Verse",
				"ApplicationCore",
				"AdvancedRenamer",

				// Needed for the TEDS-Outliner integration, can probably be removed once that is moved into an engine module
				"LevelEditor",
				"SceneOutliner",
				"WorkspaceMenuStructure",
				"SourceControl",
				"TedsCore",
				"TedsTableViewer",
				"TedsQueryStack",
				"TedsTypeInfo",
				"SubobjectDataInterface",
				"TedsAssetData",
				"TedsOperations",
				"TedsActorCompatibility",
				"TedsEditorCompatibility",
				"uLangCore",
				"TedsVerseEntityFields",
				"VerseEditor"
			}
			);

			// This module needs AutoRTFM so disable the auto disable since its in a plugin.
			// The call to `ICompatibilityProvider::AddCompatibleObject` calls into here.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}
