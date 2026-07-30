// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class EntityInteractiveVisualizers : ModuleRules
	{
		public EntityInteractiveVisualizers(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"RenderCore",
				"InteractiveToolsFramework",
				"InteractiveVisualizers",
				"TypedElementFramework",
				"ComponentVisualizerFramework",
				"Component",
				"Entity",
				"EntityLevel",
				"Verse",
				"VerseAssets",
				"VerseEngine",
				"VerseNative",
				"uLangCore",
			}
			);
		}
	}
}
