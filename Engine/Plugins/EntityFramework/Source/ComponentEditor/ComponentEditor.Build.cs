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

			PrivateIncludePathModuleNames.AddRange(
				new string[] {
					"LevelEditor",
				}
			);

			PublicDependencyModuleNames.AddRange(
				new string[] {
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Component",
					"Core",
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityLevel",
					"Solaris",
					"EntityEditor",
					"EpicGamesTemporary",
					"MetasoundEngine",
					"Niagara",
					"RigidPhysicsCore",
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
