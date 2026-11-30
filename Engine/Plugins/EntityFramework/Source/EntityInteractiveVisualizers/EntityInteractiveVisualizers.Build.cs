// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityInteractiveVisualizers : ModuleRules
	{
		public EntityInteractiveVisualizers(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			// Public because VerseComponentVisualizerProvider.h and ComponentIconVisualizer.h expose these modules' types.
			PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"ComponentVisualizerFramework",
				"Engine",
				"Entity",
				"EntityLevel",
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"EntityEditor",
				"EpicGamesTemporary",
				"RenderCore",
				"InteractiveToolsFramework",
				"InteractiveVisualizers",
				"PropertyEditor",
				"SlateCore",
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
