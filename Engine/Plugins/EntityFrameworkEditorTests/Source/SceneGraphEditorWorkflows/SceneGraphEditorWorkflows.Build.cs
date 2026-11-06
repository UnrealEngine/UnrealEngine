// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class SceneGraphEditorWorkflows : ModuleRules
	{
		public SceneGraphEditorWorkflows(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

			PrivateIncludePathModuleNames.AddRange([
				"MainFrame", // IMainFrameModule
			]);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"AssetRegistry",
					"AssetTools",
					"AutomationDriver",
					"Component",
					"ComponentVisualizers",
					"ContentBrowser",
					"Core",
					"CoreUObject",
					"DetailCustomizations",
					"EditorFramework",
					"Engine",
					"Entity",
					"EntityEditor",
					"EntityLevel",
					"EntityMetaData",
					"EntityTestSuite",
					"EpicGamesTemporary",
					"InputCore",
					"LevelEditor",
					"MassCore",
					"MassEntity",
					"PlacementMode",
					"Projects",
					"EntityPrefabEditor",
					"SubobjectEditor",
					"Execution",
					"PropertyEditor",
					"Slate",
					"SlateCore",
					"Solaris",
					"SolarisEditor",
					"TedsEditorCompatibility",
					"TedsVerseEntityFields",
					"TedsVersePathRegistry",
					"TedsTypeInfo",
					"TypedElementFramework",
					"TypedElementRuntime",
					"UnrealEd",
					"BlueprintGraph",
					"Verse",
					"VerseColors",
					"VerseNative",
					"VerseSpatialMath",
					"VerseTags",
					"VerseTagsEditor",
					"VerseTagsTestSuite",
				}
			);
		}
	}
}