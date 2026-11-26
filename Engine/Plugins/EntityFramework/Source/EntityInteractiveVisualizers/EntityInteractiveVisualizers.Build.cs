// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityInteractiveVisualizers : ModuleRules
	{
		public EntityInteractiveVisualizers(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			// Public because Public/ComponentVisualizers/VerseComponentVisualizerProvider.h exposes types from these
			// modules in its interface, so consumers of that header need their include paths.
			PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"ComponentVisualizerFramework",
				"Entity",
				"EntityLevel",
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"EntityEditor",
				"EpicGamesTemporary",
				"RenderCore",
				"InteractiveToolsFramework",
				"InteractiveVisualizers",
				"PropertyEditor",
				"TedsEditorCompatibility",
				"TypedElementFramework",
				"UnrealEd",
				"Component",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"VerseSpatialMath",
				"uLangCore",
			}
			);
		}
	}
}
