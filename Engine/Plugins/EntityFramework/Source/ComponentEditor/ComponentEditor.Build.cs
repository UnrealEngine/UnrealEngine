// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ComponentEditor : ModuleRules
	{
		public ComponentEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicIncludePaths.AddRange(
				new string[] {
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[] {
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AssetRegistry",
					"Component",
					"Core",
					"CoreUObject",
					"DeveloperSettings",
					"Engine",
					"Entity",
					"EntityLevel",
					"LevelEditor",
					"Solaris",
					"SolarisEditor",
					"EntityEditor",
					"EpicGamesTemporary",
					"MetasoundEditor",
					"MetasoundEngine",
					"Niagara",
					"TypedElementFramework",
					"TypedElementRuntime",
					"UnrealEd",
					"Verse",
					"VerseAssets",
					"VerseColors",
					"VerseEngine",
					"VerseNative",
					"VerseSpatialMath",
					"Slate",
					"SlateCore",
				}
			);
		}
	}
}
